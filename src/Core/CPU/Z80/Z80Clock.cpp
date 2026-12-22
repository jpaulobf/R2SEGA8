#include "Z80.h"
#include <stdexcept>
#include <string>

namespace R2SEGA8::Core
{
    namespace
    {
        using Byte = std::uint8_t;
        using Word = std::uint16_t;
        // Combina os bytes sem depender da ordem nativa do processador hospedeiro.
        constexpr Word word(Byte high, Byte low) { return static_cast<Word>((high << 8) | low); }

        // Após M1, agenda apenas ciclos conhecidos sem efeitos intermediários.
        // DJNZ, por exemplo, tem um T-state interno antes do deslocamento.
        enum class Following : Byte
        {
            Decode,
            Immediate,
            Immediate16,
            Prefix,
            Complete,
            Relative,
            AddHL,
            IncDec16,
            Djnz,
            LoadHL,
            Jump,
            Port
        };
        constexpr auto following = []
        {
            std::array<Following, 256> table{};
            for (unsigned op = 0; op < table.size(); ++op)
            {
                // Instruções sem prefixo que terminam em M1. Exclui operandos (HL).
                const unsigned y = (op >> 3) & 7, z = op & 7;
                if (op == 0x00 || op == 0x08 || (op < 0x40 && z == 7) ||
                    (op < 0x40 && (z == 4 || z == 5) && y != 6) ||
                    (op >= 0x40 && op < 0x80 && y != 6 && z != 6) ||
                    (op >= 0x80 && op < 0xc0 && z != 6) ||
                    op == 0x76 || op == 0xd9 || op == 0xe9 || op == 0xeb || op == 0xf3 || op == 0xfb)
                    table[op] = Following::Complete;
                else if (op == 0xcb || op == 0xed || op == 0xdd || op == 0xfd)
                    table[op] = Following::Prefix;
                else if ((op & 0xc7) == 0x46) // LD r,(HL), exceto HALT já tratado
                    table[op] = Following::LoadHL;
                else if ((op & 0xcf) == 0x09)
                    table[op] = Following::AddHL;
                else if ((op & 0xc7) == 0x03)
                    table[op] = Following::IncDec16;
                else if (op == 0x10)
                    table[op] = Following::Djnz;
                else if ((op & 0xc7) == 0xc2 || op == 0xc3)
                    table[op] = Following::Jump;
                else if ((op & 0xcf) == 0x01 || (op & 0xe7) == 0x22 || // LD rr,nn e LD com (nn)
                         (op & 0xc7) == 0xc4 || op == 0xcd)            // CALL
                    table[op] = Following::Immediate16;
                else if ((op & 0xe7) == 0x20 || op == 0x18)
                    table[op] = Following::Relative;
                else if (op == 0xd3 || op == 0xdb)
                    table[op] = Following::Port;
                else if ((op & 0xc7) == 0x06 || (op & 0xc7) == 0xc6) // LD r,n e ALU n
                    table[op] = Following::Immediate;
            }
            return table;
        }();
    }

    Z80::CycleKind Z80::firstCycle() const
    {
        if (!s_.prefix && s_.nmiPending)
            return CycleKind::NMI;
        if (!s_.prefix && s_.irq && s_.iff1 && !s_.eiDelay)
            return CycleKind::Interrupt;
        return CycleKind::Fetch;
    }

    unsigned Z80::instruction()
    {
        unsigned duration;
        flagsChanged_ = false;
        const auto first = firstCycle();
        if (first == CycleKind::NMI)
        {
            s_.nmiPending = false;
            s_.halted = false;
            s_.iff1 = false;
            access(CycleKind::NMI, s_.pc, 5);
            refresh();
            push(s_.pc);
            s_.wz = s_.pc = 0x66;
            s_.q = 0;
            s_.p = false;
            duration = 11;
        }
        else if (first == CycleKind::Interrupt)
        {
            s_.halted = false;
            s_.iff1 = s_.iff2 = false;
            if (s_.p)
                s_.f &= ~PV;
            s_.p = false;
            const auto vector = access(CycleKind::Interrupt, s_.pc, s_.im == 0 ? 6 : 7);
            refresh();
            if (s_.im == 0)
            {
                duration = execute(vector) + 2;
                if (!s_.prefix && s_.eiDelay)
                    --s_.eiDelay;
            }
            else
            {
                push(s_.pc);
                s_.wz = s_.pc = s_.im == 1 ? 0x38 : read16(word(s_.i, vector));
                duration = s_.im == 1 ? 13 : 19;
            }
            s_.q = flagsChanged_ ? s_.f : 0;
        }
        else
        {
            s_.p = false;
            duration = execute(fetch());
            if (!s_.prefix)
                finishInstruction();
        }
        return duration;
    }

    void Z80::finishInstruction()
    {
        s_.q = flagsChanged_ ? s_.f : 0;
        if (s_.eiDelay)
            --s_.eiDelay;
    }

    Byte Z80::access(CycleKind kind, Word address, unsigned length, Byte value)
    {
        if (!length && kind != CycleKind::Reti)
            return 0;
        if (!active_)
            throw std::logic_error("Unexpected Z80 transfer after M1.");
        if (cursor_ < completedCount_)
        {
            const auto &done = completed_[cursor_++];
            if (done.kind != kind || done.address != address || done.length != length || done.data != value)
                throw std::logic_error("Z80 micro-operation replay diverged.");
            decoderPins_.address = kind == CycleKind::Fetch || kind == CycleKind::NMI || kind == CycleKind::Interrupt
                                       ? done.refreshAddress
                                       : address;
            return done.result;
        }
        cycle_ = {kind, address, word(s_.i, s_.r), value, 0, 0, length};
        // Retorna ao sequenciador sem criar uma exceção para cada transferência.
        // IMPORTANTE: entre este ponto e resume(), os temporários do decodificador devem
        // permanecer triviais, sem RAII/destrutores. Nenhum periférico é consultado aqui.
        std::longjmp(yieldPoint_, 1);
    }

    void Z80::idle(unsigned length) { access(CycleKind::Internal, decoderPins_.address, length); }
    void Z80::internalCycle(unsigned length) { access(CycleKind::InternalCycle, decoderPins_.address, length); }
    Byte Z80::read(Word address) { return access(CycleKind::Read, address, 3); }
    void Z80::write(Word address, Byte value) { access(CycleKind::Write, address, 3, value); }

    void Z80::resume()
    {
        const auto elapsed = s_.cycles;
        for (;;)
        {
            s_ = initial_;
            cursor_ = 0;
            decoderPins_ = {};
#if defined(__MINGW32__) && defined(__x86_64__)
            // MinGW x64: frame nulo usa a variante sem SEH, evitando unwind a cada micro-operação.
            // O trecho suspenso contém somente temporários triviais, conforme o contrato de access().
            if (_setjmp(yieldPoint_, nullptr) == 0)
#else
            if (setjmp(yieldPoint_) == 0)
#endif
            {
                const auto expected = instruction();
                unsigned actual = 0;
                for (unsigned i = 0; i < completedCount_; ++i)
                    actual += completed_[i].length;
                if (actual != expected)
                    throw std::logic_error("Z80 internal timing mismatch: " + std::to_string(actual) + " / " + std::to_string(expected));
                active_ = false;
            }
            else
            {
                if (cycle_.kind == CycleKind::Reti)
                {
                    if (completedCount_ == completed_.size())
                        throw std::logic_error("Z80 micro-operation capacity exceeded.");
                    bus_.reti();
                    completed_[completedCount_++] = cycle_;
                    continue;
                }
            }
            break;
        }
        // Os níveis recebidos durante a instrução pertencem à linha do tempo externa.
        s_.cycles = elapsed;
        s_.irq = irqLine_;
        s_.nmiLine = nmiLevel_;
        s_.nmiPending = nmiPending_;
        s_.wait = waitLine_;
        s_.busRequest = busRequestLine_;
    }

    bool Z80::continuePrefix(Byte opcode)
    {
        // DD/FD CB d op. Depois dos dois M1, d e op usam leituras comuns.
        // resume() aplica a operação CB e agenda a escrita, se houver.
        if ((opcode == 0xdd || opcode == 0xfd) && completed_[1].result == 0xcb)
        {
            const auto ir = word(s_.i, s_.r);
            switch (completedCount_)
            {
            case 2:
                ++s_.pc;
                refresh();
                cycle_ = {CycleKind::Read, s_.pc, word(s_.i, s_.r), 0, 0, 0, 3};
                return true;
            case 3:
                ++s_.pc;
                s_.wz = static_cast<Word>(pair(2, opcode == 0xdd ? 1 : 2) +
                                          static_cast<std::int8_t>(cycle_.result));
                cycle_ = {CycleKind::Read, s_.pc, ir, 0, 0, 0, 3};
                return true;
            case 4:
                ++s_.pc;
                cycle_ = {CycleKind::Internal, cycle_.address, ir, 0, 0, 0, 2};
                return true;
            case 5:
                cycle_ = {CycleKind::Read, s_.wz, ir, 0, 0, 0, 3};
                return true;
            case 6:
                cycle_ = {CycleKind::Internal, cycle_.address, ir, 0, 0, 0, 1};
                return true;
            default:
                return false;
            }
        }
        // LDI/LDD e OUTI/OUTD, inclusive as formas repetidas. O decodificador
        // comum termina os flags e decide a repetição depois da transferência.
        if (opcode != 0xed)
            return false;
        const Byte operation = completed_[1].result & 0xe7;
        if (operation != 0xa0 && operation != 0xa3)
            return false;
        const bool output = operation == 0xa3;
        if (completedCount_ == 2)
        {
            ++s_.pc;
            refresh();
            if (output)
                cycle_ = {CycleKind::Internal, cycle_.refreshAddress, word(s_.i, s_.r), 0, 0, 0, 1};
            else
                cycle_ = {CycleKind::Read, hl(), word(s_.i, s_.r), 0, 0, 0, 3};
        }
        else if (completedCount_ == 3)
        {
            if (output)
                cycle_ = {CycleKind::Read, hl(), word(s_.i, s_.r), 0, 0, 0, 3};
            else
                cycle_ = {CycleKind::Write, pair(1), word(s_.i, s_.r), cycle_.result, 0, 0, 3};
        }
        else if (completedCount_ == 4)
        {
            if (output)
            {
                --s_.b;
                cycle_ = {CycleKind::Output, pair(0), word(s_.i, s_.r), cycle_.result, 0, 0, 4};
            }
            else
                cycle_ = {CycleKind::Internal, cycle_.address, word(s_.i, s_.r), 0, 0, 0, 2};
        }
        else
            return false;
        return true;
    }

    bool Z80::continueFetch()
    {
        if (completed_[0].kind != CycleKind::Fetch || initial_.prefix)
            return false;
        const Byte opcode = completed_[0].result;
        const auto next = following[opcode];
        if (next == Following::Decode)
            return false;
        if (completedCount_ > 1)
        {
            if (next == Following::Prefix)
                return continuePrefix(opcode);
            // Ao restaurar um snapshot, flagsChanged_ pode vir de outra instrução.
            flagsChanged_ = false;
            if (next == Following::AddHL)
            {
                // ADD HL,rr conserva os dois ciclos internos de 4 e 3 T-states.
                if (completedCount_ == 2)
                {
                    cycle_ = {CycleKind::InternalCycle, cycle_.address, word(s_.i, s_.r), 0, 0, 0, 3};
                    return true;
                }
                add16(pair(opcode >> 4), 0);
            }
            else if (next == Following::IncDec16)
            {
                const unsigned p = opcode >> 4;
                setPair(p, static_cast<Word>(pair(p) + ((opcode & 8) ? -1 : 1)));
            }
            else if (next == Following::Immediate && opcode != 0x36) // LD (HL),n ainda precisa escrever
            {
                ++s_.pc;
                const unsigned y = (opcode >> 3) & 7;
                if (opcode < 0x40)
                    setReg(y, 0, 0, cycle_.result);
                else
                    alu(y, cycle_.result);
            }
            else if (completedCount_ == 3 && (opcode & 0xcf) == 0x01) // LD rr,nn
            {
                ++s_.pc;
                setPair(opcode >> 4, word(cycle_.result, completed_[1].result));
            }
            else if (next == Following::LoadHL)
                setReg((opcode >> 3) & 7, 0, cycle_.address, cycle_.result);
            else if (next == Following::Jump && completedCount_ == 3)
            {
                ++s_.pc;
                s_.wz = word(cycle_.result, completed_[1].result);
                if (opcode == 0xc3 || condition((opcode >> 3) & 7))
                    s_.pc = s_.wz;
            }
            else if (next == Following::Relative || next == Following::Djnz)
            {
                // DJNZ estende M1 em um T-state antes de ler o deslocamento.
                // B muda ao fim da leitura. PC e WZ recebem o destino só
                // depois dos cinco T-states internos do salto tomado.
                if (cycle_.kind == CycleKind::Internal)
                {
                    cycle_ = {CycleKind::Read, s_.pc, word(s_.i, s_.r), 0, 0, 0, 3};
                    return true;
                }
                if (cycle_.kind == CycleKind::Read)
                {
                    ++s_.pc;
                    const bool take = next == Following::Djnz ? --s_.b != 0
                                                              : opcode == 0x18 || condition((opcode >> 3) & 3);
                    if (take)
                    {
                        cycle_ = {CycleKind::InternalCycle, cycle_.address, word(s_.i, s_.r), 0, 0, 0, 5};
                        return true;
                    }
                }
                else
                {
                    const auto &operand = completed_[completedCount_ - 2];
                    const auto displacement = static_cast<std::int8_t>(operand.result);
                    s_.wz = s_.pc = static_cast<Word>(s_.pc + displacement);
                }
            }
            else if (completedCount_ == 2 && next == Following::Port)
            {
                const bool output = opcode == 0xd3;
                cycle_ = {output ? CycleKind::Output : CycleKind::Input, word(s_.a, cycle_.result),
                          word(s_.i, s_.r), output ? s_.a : Byte{0}, 0, 0, 4};
                ++s_.pc;
                return true;
            }
            else if (completedCount_ == 2 && (next == Following::Immediate16 || next == Following::Jump))
            {
                ++s_.pc;
                cycle_ = {CycleKind::Read, s_.pc, word(s_.i, s_.r), 0, 0, 0, 3};
                return true;
            }
            else
                return false;
            active_ = false;
            finishInstruction();
            return true;
        }

        if (next == Following::Complete && (cycle_.length != 4 || cycle_.address != initial_.pc || cycle_.data))
            throw std::logic_error("Invalid Z80 M1 cycle.");

        // Avança como fetch()/immediate(), sem repetir a leitura do barramento.
        ++s_.pc;
        refresh();
        if (next == Following::Complete)
        {
            // O ciclo M1 já terminou. Só restam cálculos de registradores.
            // access() rejeita qualquer nova transferência fora do sequenciador.
            active_ = false;
            flagsChanged_ = false;
            if (base(opcode, 0) != 4)
                throw std::logic_error("Unexpected Z80 M1 duration.");
            finishInstruction();
        }
        else if (next == Following::AddHL)
            cycle_ = {CycleKind::InternalCycle, cycle_.refreshAddress, word(s_.i, s_.r), 0, 0, 0, 4};
        else if (next == Following::IncDec16)
            cycle_ = {CycleKind::Internal, cycle_.refreshAddress, word(s_.i, s_.r), 0, 0, 0, 2};
        else if (next == Following::Djnz)
            cycle_ = {CycleKind::Internal, cycle_.refreshAddress, word(s_.i, s_.r), 0, 0, 0, 1};
        else if (next == Following::LoadHL)
            cycle_ = {CycleKind::Read, hl(), word(s_.i, s_.r), 0, 0, 0, 3};
        else if (next == Following::Prefix)
        {
            if (opcode == 0xdd || opcode == 0xfd)
                s_.q = 0;
            cycle_ = {CycleKind::Fetch, s_.pc, word(s_.i, s_.r), 0, 0, 0, 4};
        }
        else
            cycle_ = {CycleKind::Read, s_.pc, word(s_.i, s_.r), 0, 0, 0, 3};
        return true;
    }

    bool Z80::tick()
    {
        std::uint64_t remaining = 1;
        return advanceCycle(remaining);
    }

    inline bool Z80::advanceCycle(std::uint64_t &remaining)
    {
        // Durante BUSACK, nenhuma instrução ou interrupção nova pode começar.
        if (!active_ && busRequestLine_)
        {
            pins_ = {};
            pins_.signals = Z80Pins::BusAck;
            pins_.addressValid = false;
            ++s_.cycles;
            bus_.clock(pins_);
            --remaining;
            return false;
        }
        if (!active_)
        {
            initial_ = s_;
            completedCount_ = 0;
            active_ = true;
            // Sem interrupção aceita, o primeiro ciclo é sempre M1, inclusive
            // em HALT. O barramento só lê o opcode na fase 2, como nos prefixos.
            const auto first = firstCycle();
            if (first == CycleKind::Fetch)
            {
                if (!s_.halted)
                    s_.p = false;
                cycle_ = {CycleKind::Fetch, s_.pc, word(s_.i, s_.r), 0, 0, 0, 4};
            }
            else
            {
                if (first == CycleKind::NMI)
                    nmiPending_ = false;
                resume();
            }
        }
        const auto kind = cycle_.kind;
        auto phase = cycle_.phase;
        if (s_.busRequest && phase == 0 && kind != CycleKind::Internal)
        {
            pins_ = {cycle_.address, 0, Z80Pins::BusAck, false, false};
            ++s_.cycles;
            bus_.clock(pins_);
            --remaining;
            return false;
        }

        // Fases a partir de zero. A tabela descreve os sinais e o instante
        // da transferência. O barramento fornece o dado no próprio T-state.
        using P = Z80Pins;
        enum Action : Byte
        {
            NoAction,
            ReadMemory,
            WriteMemory,
            ReadPort,
            WritePort,
            Acknowledge,
            DriveData
        };
        struct Phase
        {
            Byte signals = 0;
            Action action = NoAction;
            bool refresh = false, wait = false;
        };
        static constexpr auto phases = []
        {
            std::array<std::array<Phase, 8>, unsigned(CycleKind::Reti) + 1> table{};
            constexpr Byte read = P::Memory | P::Read, refresh = P::Refresh | P::Memory;
            auto &fetch = table[unsigned(CycleKind::Fetch)];
            fetch[0] = {P::M1};
            fetch[1] = {P::M1 | read, NoAction, false, true};
            fetch[2] = {refresh, ReadMemory, true};
            fetch[3] = {refresh, NoAction, true};
            table[unsigned(CycleKind::NMI)] = fetch;
            table[unsigned(CycleKind::NMI)][4] = {0, NoAction, true};
            table[unsigned(CycleKind::Read)][1] = {read, NoAction, false, true};
            table[unsigned(CycleKind::Read)][2] = {0, ReadMemory};
            table[unsigned(CycleKind::Write)][1] = {P::Memory | P::Write, DriveData, false, true};
            table[unsigned(CycleKind::Write)][2] = {0, WriteMemory};
            table[unsigned(CycleKind::Input)][2] = {P::IO | P::Read, NoAction, false, true};
            table[unsigned(CycleKind::Input)][3] = {0, ReadPort};
            table[unsigned(CycleKind::Output)][2] = {P::IO | P::Write, DriveData, false, true};
            table[unsigned(CycleKind::Output)][3] = {0, WritePort};
            auto &irq = table[unsigned(CycleKind::Interrupt)];
            irq[0] = irq[1] = {P::M1};
            irq[2] = {P::M1 | P::IO};
            irq[3] = {P::M1 | P::IO, NoAction, false, true};
            irq[4] = {refresh, Acknowledge, true};
            irq[5] = {refresh, NoAction, true};
            irq[6] = {0, NoAction, true};
            return table;
        }();
        const auto clockPhase = [&](const Phase &step)
        {
            pins_ = {step.refresh ? cycle_.refreshAddress : cycle_.address, 0, step.signals};
            // A maioria dos T-states só atualiza os pinos.
            if (step.action != NoAction)
            {
                switch (step.action)
                {
                case ReadMemory:
                    pins_.data = cycle_.result = bus_.readMemory(cycle_.address);
                    pins_.dataValid = true;
                    break;
                case WriteMemory:
                    bus_.writeMemory(cycle_.address, cycle_.data);
                    break;
                case ReadPort:
                    pins_.data = cycle_.result = bus_.input(cycle_.address);
                    pins_.dataValid = true;
                    break;
                case WritePort:
                    bus_.output(cycle_.address, cycle_.data);
                    break;
                case Acknowledge:
                    pins_.data = cycle_.result = bus_.interruptAcknowledge();
                    pins_.dataValid = true;
                    break;
                case DriveData:
                    pins_.data = cycle_.data;
                    pins_.dataValid = true;
                    break;
                case NoAction:
                    break;
                }
            }
            ++s_.cycles;
            bus_.clock(pins_);
            --remaining;
            // WAIT pode mudar dentro de clock(). A fase de espera não
            // transfere dados e será repetida no próximo T-state.
            if (step.wait && waitLine_)
                return false;
            cycle_.phase = ++phase;
            return true;
        };

        // Em M1 e leituras completas, os sinais de cada fase são constantes.
        // BUSREQ só é aceito entre ciclos. WAIT ainda pode interromper T2.
        if (phase == 0 && kind == CycleKind::Fetch && cycle_.length == 4 && remaining >= 4)
        {
            constexpr auto &fetch = phases[unsigned(CycleKind::Fetch)];
            if (!clockPhase(fetch[0]) || !clockPhase(fetch[1]) ||
                !clockPhase(fetch[2]) || !clockPhase(fetch[3]))
                return false;
        }
        else if (phase == 0 && kind == CycleKind::Read && cycle_.length == 3 && remaining >= 3)
        {
            constexpr auto &read = phases[unsigned(CycleKind::Read)];
            if (!clockPhase(read[0]) || !clockPhase(read[1]) || !clockPhase(read[2]))
                return false;
        }
        else
        {
            // Os ciclos internos longos têm todas as entradas vazias.
            const auto &sequence = phases[unsigned(kind)];
            do
            {
                if (!clockPhase(sequence[phase & 7]))
                    return false;
            } while (remaining && phase != cycle_.length);
            if (phase != cycle_.length)
                return false;
        }

        if (completedCount_ == completed_.size())
            throw std::logic_error("Z80 micro-operation capacity exceeded.");
        completed_[completedCount_++] = cycle_;
        // Em HALT, M1 lê a memória e renova R, mas ignora o opcode e
        // mantém PC. Os sinais recebidos durante a busca ficam em s_.
        if (s_.halted && kind == CycleKind::Fetch && completedCount_ == 1)
        {
            refresh();
            s_.q = 0;
            s_.p = false;
            active_ = false;
        }
        else if (!continueFetch())
            resume();
        return !active_;
    }

    unsigned Z80::step()
    {
        const auto start = s_.cycles;
        while (!tick())
        {
        }
        return static_cast<unsigned>(s_.cycles - start);
    }

    std::uint64_t Z80::runCycles(std::uint64_t budget)
    {
        auto remaining = budget;
        while (remaining)
            advanceCycle(remaining);
        return budget;
    }

    Z80::Snapshot Z80::snapshot() const
    {
        Snapshot result;
        result.state = s_;
        result.initial = initial_;
        result.pins = pins_;
        result.completed = completed_;
        result.cycle = cycle_;
        result.completedCount = completedCount_;
        result.active = active_;
        return result;
    }

    void Z80::restore(const Snapshot &saved)
    {
        const auto validState = [](const State &s)
        { return s.im <= 2 && s.eiDelay <= 2 &&
                 (s.prefix == 0 || s.prefix == 0xdd || s.prefix == 0xfd); };
        const auto validCycle = [](const Cycle &c)
        { return static_cast<unsigned>(c.kind) <= static_cast<unsigned>(CycleKind::Reti) &&
                 c.phase <= c.length && c.length <= 64; };
        if (!validState(saved.state) || !validState(saved.initial) || saved.completedCount > saved.completed.size() ||
            !validCycle(saved.cycle) ||
            (saved.active && (saved.cycle.kind == CycleKind::Reti || saved.cycle.length == 0 ||
                              saved.cycle.phase >= saved.cycle.length || saved.completedCount == saved.completed.size())))
            throw std::invalid_argument("Invalid Z80 snapshot.");
        for (unsigned i = 0; i < saved.completedCount; ++i)
            if (!validCycle(saved.completed[i]) ||
                (saved.completed[i].kind == CycleKind::Reti
                     ? saved.completed[i].length != 0 || saved.completed[i].phase != 0
                     : saved.completed[i].length == 0 || saved.completed[i].phase != saved.completed[i].length))
                throw std::invalid_argument("Invalid Z80 cycle snapshot.");
        // O snapshot é opaco: todos os campos foram produzidos pela própria CPU.
        active_ = false;
        installState(saved.state);
        initial_ = saved.initial;
        pins_ = saved.pins;
        completed_ = saved.completed;
        cycle_ = saved.cycle;
        completedCount_ = saved.completedCount;
        active_ = saved.active;
    }
}