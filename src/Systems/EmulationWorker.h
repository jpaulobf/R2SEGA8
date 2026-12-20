#pragma once

#include <condition_variable>
#include <future>
#include <mutex>
#include <thread>
#include <utility>

namespace R2SEGA8::Systems
{
    class EmulationWorker
    {
    public:
        EmulationWorker() : thread_([this]
                                    { run(); }) {}

        ~EmulationWorker()
        {
            {
                std::lock_guard lock(mutex_);
                stopping_ = true;
            }
            ready_.notify_one();
            thread_.join();
        }

        // O apresentador só dispara o trabalho depois de copiar o quadro.
        // Mesmo se o Present falhar, as referências do lote continuam válidas até o fim.
        template <class Advance, class Present>
        bool duringPresentation(Advance advance, Present present)
        {
            std::future<void> result;
            try
            {
                present([&]
                        { result = submit(std::packaged_task<void()>(advance)); });
            }
            catch (...)
            {
                if (result.valid())
                    result.wait();
                throw;
            }
            if (!result.valid())
                return false;
            result.get();
            return true;
        }

    private:
        // A thread principal recolhe o resultado antes de despachar outro lote.
        std::future<void> submit(std::packaged_task<void()> job)
        {
            auto result = job.get_future();
            {
                std::lock_guard lock(mutex_);
                job_ = std::move(job);
            }
            ready_.notify_one();
            return result;
        }

        void run()
        {
            for (;;)
            {
                std::packaged_task<void()> job;
                {
                    std::unique_lock lock(mutex_);
                    ready_.wait(lock, [this]
                                { return stopping_ || job_.valid(); });
                    if (!job_.valid())
                        return;
                    job = std::move(job_);
                }
                job();
            }
        }

        std::mutex mutex_;
        std::condition_variable ready_;
        std::packaged_task<void()> job_;
        bool stopping_ = false;
        std::thread thread_;
    };
}