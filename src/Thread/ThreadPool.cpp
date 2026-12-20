#include "Thread/ThreadPool.h"

#include <algorithm>
#include <stdexcept>

namespace X_Y
{
    thread_local ThreadPool *ThreadPool::s_CurrentPool = nullptr;

    ThreadPool::ThreadPool(std::size_t workerCount)
    {
        if (workerCount == 0)
            workerCount = std::max(1u, std::thread::hardware_concurrency());

        m_Workers.reserve(workerCount);
        try
        {
            for (std::size_t i = 0; i < workerCount; ++i)
            {
                m_Workers.emplace_back([this](std::stop_token)
                {
                    WorkerLoop();
                });
            }
        }
        catch (...)
        {
            Shutdown();
            throw;
        }
    }

    ThreadPool::~ThreadPool()
    {
        Shutdown();
    }

    void ThreadPool::Shutdown()
    {
        if (s_CurrentPool == this)
            throw std::logic_error("ThreadPool::Shutdown cannot be called by its own task");

        std::lock_guard<std::mutex> shutdownLock(m_ShutdownMutex);
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_Stopping = true;
        }
        m_Condition.notify_all();

        for (std::jthread &worker : m_Workers)
            worker.join();
    }

    bool ThreadPool::IsShutdown() const
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        return m_Stopping;
    }

    void ThreadPool::WorkerLoop()
    {
        s_CurrentPool = this;
        for (;;)
        {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> lock(m_Mutex);
                m_Condition.wait(lock, [this] { return m_Stopping || !m_Tasks.empty(); });
                if (m_Tasks.empty())
                {
                    s_CurrentPool = nullptr;
                    return;
                }

                task = std::move(m_Tasks.front());
                m_Tasks.pop();
            }

            task();
        }
    }
}
