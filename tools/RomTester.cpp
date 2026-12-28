#include "Systems/BoardFactory.h"
#include "Common/RomFile.h"
#include "Common/Hash.h"
#include "RomReport.h"
#include <zlib.h>
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <thread>

namespace fs = std::filesystem;
using namespace R2SEGA8::Core;
namespace Common = R2SEGA8::Common;
using Common::SystemType;

namespace
{
    struct Console
    {
        const char *key;
        SystemType type;
        const char *directory;
    };

    constexpr Console consoles[] = {
        {"sg1000", SystemType::SG1000, R"(E:\Entretenimento\Emuladores\Roms\SG-1000)"},
        {"sms", SystemType::MasterSystem, R"(E:\Entretenimento\Emuladores\Roms\SMS)"},
        {"sgg", SystemType::GameGear, R"(E:\Entretenimento\Emuladores\Roms\SGG)"}};

    struct Options
    {
        const Console *console = nullptr;
        fs::path directory;
        fs::path output;
        std::string filter, strategy = "auto";
        unsigned seconds = 90, limit = 0, jobs = 3;
    };

    std::string lower(std::string s)
    {
        for (char &c : s)
            if (c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
        return s;
    }

    Options parse(int argc, char **argv)
    {
        Options opt;
        for (int i = 1; i < argc; ++i)
        {
            const std::string key = argv[i];
            if (key == "--help")
            {
                std::cout << "R2SEGA8-Tester --console sg1000|sms|sgg [--rom-dir pasta] [--output pasta] [--filter texto] [--limit N]\n"
                             "  [--seconds 1..600] [--jobs 1..16] [--strategy auto|start|a|b|observe]\n";
                std::exit(0);
            }
            if (key == "--console" || (i == 1 && !key.empty() && key.front() != '-'))
            {
                if (opt.console)
                    throw std::invalid_argument("Informe apenas um console.");
                if (key == "--console" && ++i == argc)
                    throw std::invalid_argument("Falta o console: sg1000, sms ou sgg.");
                const auto name = lower(argv[i]);
                for (const auto &console : consoles)
                    if (name == console.key)
                        opt.console = &console;
                if (!opt.console)
                    throw std::invalid_argument("Console invalido. Use sg1000, sms ou sgg.");
                continue;
            }
            if (++i == argc)
                throw std::invalid_argument("Falta valor para " + key);
            const std::string value = argv[i];
            auto number = [&](unsigned maximum)
            {
                if (value.empty() || value.size() > 7 || value.find_first_not_of("0123456789") != std::string::npos)
                    throw std::invalid_argument("Valor invalido para " + key);
                const auto n = std::stoul(value);
                if (!n || n > maximum)
                    throw std::invalid_argument("Valor invalido para " + key);
                return unsigned(n);
            };
            if (key == "--rom-dir")
                opt.directory = fs::path(value);
            else if (key == "--output")
                opt.output = fs::path(value);
            else if (key == "--filter")
                opt.filter = lower(value);
            else if (key == "--seconds")
                opt.seconds = number(600);
            else if (key == "--limit")
                opt.limit = number(9999999);
            else if (key == "--jobs")
                opt.jobs = number(16);
            else if (key == "--strategy")
                opt.strategy = lower(value);
            else
                throw std::invalid_argument("Opcao desconhecida: " + key);
        }
        if (!opt.console)
            throw std::invalid_argument("Console obrigatorio. Use R2SEGA8-Tester --console sg1000|sms|sgg");
        if (opt.directory.empty())
            opt.directory = opt.console->directory;
        const auto &s = opt.strategy;
        if (s != "auto" && s != "start" && s != "a" && s != "b" && s != "observe")
            throw std::invalid_argument("Estrategia invalida");
        if (opt.output.empty())
            opt.output = opt.directory / "output";
        return opt;
    }

    std::vector<fs::path> scan(const Options &opt)
    {
        std::vector<fs::path> files;
        for (auto &item : fs::directory_iterator(opt.directory))
        {
            const auto &p = item.path();
            const auto ext = lower(p.extension().u8string());
            if ((ext == ".zip" || Common::systemFromExtension(ext) == opt.console->type) &&
                item.is_regular_file() && lower(p.filename().u8string()).find(opt.filter) != std::string::npos)
                files.push_back(p);
        }
        std::sort(files.begin(), files.end());
        if (opt.limit && files.size() > opt.limit)
            files.resize(opt.limit);
        if (files.empty())
            throw std::runtime_error("Nenhuma ROM encontrada.");
        return files;
    }

    // PNG RGB sem filtros, com uma linha por vez na ordem do framebuffer do VDP.
    using Bytes = std::vector<std::uint8_t>;
    void append32(Bytes &dest, std::uint32_t value)
    {
        for (int shift = 24; shift >= 0; shift -= 8)
            dest.push_back(std::uint8_t(value >> shift));
    }

    void chunk(Bytes &png, const char *type, const Bytes &data)
    {
        append32(png, std::uint32_t(data.size()));
        const auto offset = png.size();
        png.insert(png.end(), type, type + 4);
        png.insert(png.end(), data.begin(), data.end());
        append32(png, crc32(0, png.data() + offset, uInt(data.size() + 4)));
    }

    // O LCD do Game Gear pode começar no meio de uma linha do raster.
    Bytes sample(const Board &board)
    {
        const auto frame = board.videoFrame();
        if (!frame.rgba || !frame.width || !frame.height || frame.pitch < frame.width * 4)
            throw std::runtime_error("Quadro de vídeo inválido");
        Bytes raw;
        raw.reserve((frame.width * 3 + 1) * frame.height);
        for (unsigned y = 0; y < frame.height; ++y)
        {
            raw.push_back(0); // Filtro PNG por linha.
            auto pixel = frame.rgba + y * frame.pitch;
            for (unsigned x = 0; x < frame.width; ++x, pixel += 4)
            {
                raw.push_back(pixel[0]);
                raw.push_back(pixel[1]);
                raw.push_back(pixel[2]);
            }
        }
        return raw;
    }

    void writePng(const fs::path &path, VideoFrame frame, const Bytes &raw)
    {
        Bytes header, png{137, 80, 78, 71, 13, 10, 26, 10};
        append32(header, frame.width);
        append32(header, frame.height);
        header.insert(header.end(), {8, 2, 0, 0, 0});
        chunk(png, "IHDR", header);
        uLongf size = compressBound(uLong(raw.size()));
        Bytes compressed(size);
        if (compress2(compressed.data(), &size, raw.data(), uLong(raw.size()), 3) != Z_OK)
            throw std::runtime_error("Erro ao compactar PNG");
        compressed.resize(size);
        chunk(png, "IDAT", compressed);
        chunk(png, "IEND", {});
        std::ofstream file;
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file.open(path, std::ios::binary);
        file.write(reinterpret_cast<const char *>(png.data()), png.size());
        file.close();
    }

    struct Result
    {
        std::string name, info, error;
        std::vector<std::string> warnings;
        std::vector<std::pair<unsigned, std::string>> images;
        unsigned pc = 0, seconds = 0, probes = 0, changes = 0;
        bool audio = false, response = false;
        int status() const { return !error.empty() ? 2 : !warnings.empty() ? 1
                                                                           : 0; }
    };

    Common::ButtonMask buttons(const std::string &strategy, bool useStart, unsigned t, unsigned f)
    {
        using Common::Button;
        using Common::mask;
        if (strategy == "observe" || t < 3)
            return 0;
        if (strategy == "auto" && t >= 30 && t % 10 < 3)
        {
            auto pad = mask(Button::Right);
            if (t % 10 == 1)
                pad |= mask(Button::A);
            if (t % 10 == 2)
                pad |= mask(Button::B);
            return pad;
        }
        if (f >= 8 || t % 2)
            return 0;
        // Start aciona Pause/NMI nos consoles de mesa e no Game Gear em modo SMS.
        if (strategy == "start" || (useStart && (t == 4 || t == 8 || (strategy == "auto" && t % 12 == 0))))
            return mask(Button::Start);
        if (strategy == "b" || (strategy == "auto" && t % 6 == 0))
            return mask(Button::B);
        return mask(Button::A);
    }

    std::string hexPc(unsigned pc)
    {
        std::ostringstream s;
        s << '$' << std::hex << std::uppercase << std::setw(4) << std::setfill('0') << pc;
        return s.str();
    }

    void testRom(const Options &opt, const fs::path &path, const std::string &prefix, Result &r)
    {
        const auto type = opt.console->type;
        std::string entry;
        auto bytes = Common::readRomFile(path, &entry, type);
        Cartridge cartridge(path, std::move(bytes), entry);
        const bool useStart = type == SystemType::GameGear && cartridge.profile() != CartridgeProfile::GameGearSMS;
        auto board = R2SEGA8::Systems::createBoard(type, std::move(cartridge));
        const auto cycles = board->cyclesPerFrame();
        const auto hz = board->clockFrequency();
        if (!cycles || !hz)
            throw std::runtime_error("Temporização de vídeo indisponível");
        if (lower(path.extension().u8string()) == ".zip")
            r.info = entry + " · ";
        r.info += board->consoleProfile() == Common::ConsoleProfile::PAL ? "PAL" : "NTSC";

        // Arredonda o total acumulado para acompanhar a frequência de cada placa.
        const auto framesUntil = [&](unsigned s)
        { return (std::uint64_t(s) * hz + cycles / 2) / cycles; };
        const auto &cpu = board->cpu().state();
        std::uint64_t lastHash = 0;
        unsigned black = 0, still = 0, loop = 0, halted = 0;
        std::vector<float> audio;
        for (unsigned t = 0; t < opt.seconds; ++t)
        {
            const auto frames = framesUntil(t + 1) - framesUntil(t);
            std::unique_ptr<Board> neutral;
            if (!r.response && (t == 4 || t == 8 || t == 12 || t == 18 || t == 24 || t == 30 || t == 60) &&
                buttons(opt.strategy, useStart, t, 0))
            {
                neutral = R2SEGA8::Systems::createBoard(type, board->cartridge());
                neutral->loadState(board->saveState());
                neutral->setButtons(0, 0);
                ++r.probes;
            }
            unsigned minPc = 0xffff, maxPc = 0;
            bool allHalted = true;
            for (unsigned f = 0; f < frames; ++f)
            {
                board->setButtons(0, buttons(opt.strategy, useStart, t, f));
                board->runCycles(cycles);
                r.pc = cpu.pc;
                minPc = std::min(minPc, r.pc);
                maxPc = std::max(maxPc, r.pc);
                allHalted &= cpu.halted;
                board->takeAudio(audio);
                if (!r.audio)
                    r.audio = std::any_of(audio.begin(), audio.end(), [](float v)
                                          { return std::abs(v) > 0.001f; });
                if (neutral)
                {
                    neutral->runCycles(cycles);
                    neutral->takeAudio(audio);
                }
            }
            const auto pixels = sample(*board);
            if (neutral && pixels != sample(*neutral))
                r.response = true;
            const auto hash = Common::fnv1a64(pixels);
            const bool dark = std::all_of(pixels.begin(), pixels.end(), [](auto v)
                                          { return v == 0; });
            if (t && hash != lastHash)
                ++r.changes;
            still = t && hash == lastHash ? still + 1 : 0;
            black = dark ? black + 1 : 0;
            halted = allHalted ? halted + 1 : 0;
            loop = maxPc - minPc <= 16 ? loop + 1 : 0;
            lastHash = hash;
            const unsigned s = r.seconds = t + 1;
            if (s == 3 || s == 10 || s == 20 || s == 30 || s == 45 || s == 60 || s == 90 || s == opt.seconds)
            {
                auto image = "images/" + prefix + "-" + std::to_string(s) + ".png";
                writePng(opt.output / image, board->videoFrame(), pixels);
                r.images.emplace_back(s, image);
            }
        }
        if (black >= 5)
            r.warnings.push_back("Tela preta por " + std::to_string(black) + " s");
        else if (still >= 12)
            r.warnings.push_back("Imagem estática por " + std::to_string(still) + " s");
        // HALT também é usado para aguardar interrupções de vídeo no Z80.
        if (halted >= 5 && still >= 5)
            r.warnings.push_back("Z80 em HALT nas amostras finais");
        else if (loop >= 5 && still >= 5)
            r.warnings.push_back("Possível loop do Z80");
        if (!r.audio && r.seconds >= 10)
            r.warnings.push_back("Sem áudio detectado");
        if (r.probes >= 2 && !r.response)
            r.warnings.push_back("Sem resposta visual nas sondagens");
    }

    std::string escape(const std::string &text)
    {
        std::string out;
        for (char c : text)
        {
            if (c == '&')
                out += "&amp;";
            else if (c == '<')
                out += "&lt;";
            else if (c == '>')
                out += "&gt;";
            else
                out += c;
        }
        return out;
    }

    const char *labels[] = {"Sem alertas", "Revisar", "Falhas"};

    void report(const fs::path &path, const Options &opt, const std::vector<Result> &results, size_t done)
    {
        unsigned counts[3]{};
        for (const auto &r : results)
            if (!r.name.empty())
                ++counts[r.status()];
        auto tmp = path;
        tmp += ".tmp";
        std::ofstream out;
        out.exceptions(std::ios::badbit | std::ios::failbit);
        out.open(tmp, std::ios::binary);
        out << reportStart << "<b>" << Common::systemName(opt.console->type) << "</b><small>"
            << done << " / " << results.size() << (results.size() == 1 ? " arquivo · " : " arquivos · ")
            << opt.seconds << " s · Controle: " << opt.strategy << "</small></header>"
                                                                   "<details><summary>Como interpretar os resultados</summary>"
                                                                   "<p>As capturas usam tempo emulado conforme a frequência da placa. Cada sondagem compara um segundo com e sem comandos "
                                                                   "a partir do mesmo estado. Uma diferença visual não confirma que a primeira fase começou. "
                                                                   "Menus, pausas e cenas silenciosas podem gerar alertas. Clique em uma captura e use as setas para navegar.</p></details>"
                                                                   "<nav><input type=search placeholder='Pesquisar jogo…' aria-label='Pesquisar jogo'><button>Todos "
            << done << "</button>";
        for (int i = 0; i < 3; ++i)
            out << "<button>" << labels[i] << " " << counts[i] << "</button>";
        out << "<output></output></nav><main>\n";
        for (auto &r : results)
        {
            if (r.name.empty())
                continue;
            out << "<article data-s=\"" << r.status() << "\"><h2><strong>" << escape(r.name)
                << "</strong><small>" << escape(r.info) << "</small><span>" << labels[r.status()] << "</span></h2>";
            if (!r.error.empty() || !r.warnings.empty())
            {
                out << "<ul>";
                if (!r.error.empty())
                    out << "<li>" << escape(r.error) << "</li>";
                for (auto &w : r.warnings)
                    out << "<li>" << escape(w) << "</li>";
                out << "</ul>";
            }
            if (r.seconds)
            {
                out << "<div class=shots>";
                for (auto &[s, image] : r.images)
                    out << "<a href=\"" << image << "\"><img loading=lazy alt='Captura' src=\"" << image << "\">"
                        << s << " s</a>";
                out << "</div><footer>PC " << hexPc(r.pc) << " · Áudio " << (r.audio ? "detectado" : "não detectado")
                    << " · Mudanças entre amostras: " << r.changes << " · Controle: "
                    << (!r.probes ? "não avaliado" : r.response ? "efeito visual detectado"
                                                                : "sem efeito visual observado")
                    << "</footer>";
            }
            out << "</article>\n";
        }
        out << reportEnd;
        out.close();
        fs::rename(tmp, path);
    }
}

int main(int argc, char **argv)
try
{
    const auto opt = parse(argc, argv);
    const auto files = scan(opt);
    fs::create_directories(opt.output / "images");
    const auto now = std::time(nullptr);
    std::ostringstream stamp;
    stamp << "R2SEGA8-" << opt.console->key << "-" << std::put_time(std::localtime(&now), "%Y%m%d-%H%M%S");
    auto id = stamp.str();
    for (unsigned n = 1; fs::exists(opt.output / (id + ".html")); ++n)
        id = stamp.str() + "-" + std::to_string(n);
    const auto path = opt.output / (id + ".html");
    std::vector<Result> results(files.size());
    report(path, opt, results, 0);
    std::cout << Common::systemName(opt.console->type) << " | " << files.size()
              << (files.size() == 1 ? " arquivo | HTML: " : " arquivos | HTML: ") << path.u8string() << std::endl;
    std::atomic<size_t> next{0};
    std::mutex lock;
    size_t done = 0;
    std::exception_ptr failure;
    auto work = [&]
    {
        try
        {
            for (;;)
            {
                const auto i = next.fetch_add(1);
                if (i >= files.size())
                    break;
                Result r;
                r.name = files[i].filename().u8string();
                try
                {
                    testRom(opt, files[i], id + "-" + std::to_string(i + 1), r);
                }
                catch (const std::exception &e)
                {
                    r.error = e.what();
                }
                std::lock_guard<std::mutex> guard(lock);
                results[i] = std::move(r);
                std::cout << "[" << ++done << "/" << files.size() << "] " << labels[results[i].status()]
                          << " - " << results[i].name << std::endl;
                report(path, opt, results, done);
            }
        }
        catch (...)
        {
            std::lock_guard<std::mutex> guard(lock);
            failure = std::current_exception();
            next = files.size();
        }
    };
    std::vector<std::thread> pool;
    pool.reserve(opt.jobs);
    try
    {
        for (unsigned i = 1; i < std::min<size_t>(opt.jobs, files.size()); ++i)
            pool.emplace_back(work);
    }
    catch (const std::system_error &)
    {
        std::cerr << "Usando menos tarefas simultaneos.\n";
    }
    work();
    for (auto &thread : pool)
        thread.join();
    if (failure)
        std::rethrow_exception(failure);
    std::cout << "Relatorio concluido em " << path.u8string() << std::endl;
    return 0;
}
catch (const std::exception &e)
{
    std::cerr << "R2SEGA8-Tester: " << e.what() << '\n';
    return 1;
}