#pragma once
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <optional>
#include <queue>
#include <thread>
#include <vector>
#include <chrono>

template <typename Job>
class ThreadPool
{
public:
    // Starts `workers` threads, each running workerLoop(); jobs go to `handler`
    ThreadPool(std::size_t workers, std::size_t maxQueued, std::function<void(Job)> handler)
        : handler_(std::move(handler)), maxQueued_(maxQueued)
    {
        // Each thread runs this->workerLoop(). A member function needs the object it runs
        // on, so the thread gets both: the function's address and `this`.
        for (std::size_t i = 0; i < workers; i++)
        {
            workers_.emplace_back(&ThreadPool::workerLoop, this);
        }
    }

    // Stops the pool and joins every worker. A std::thread destroyed while still
    // joinable calls std::terminate, so every one of them must be joined here.
    ~ThreadPool()
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        } // unlock before notifying, so woken workers can take the lock straight away
        workAvailable_.notify_all();
        for (std::thread &worker : workers_)
        {
            if (worker.joinable())
            {
                worker.join(); // waits for that worker's workerLoop() to return
            }
        }
    }

    ThreadPool(const ThreadPool &) = delete;
    ThreadPool &operator=(const ThreadPool &) = delete;

    bool submit(Job job) // false if the queue is full or the pool is stopping (step 2)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_ || queue_.size() >= maxQueued_)
        {
            return false;
        }
        queue_.push(std::move(job));
        workAvailable_.notify_one();
        return true;
    }
    bool shutdown(std::chrono::steady_clock::time_point deadline) // step 2
    {
        std::unique_lock<std::mutex> lock(mutex_);
        stopping_ = true;
        workAvailable_.notify_all();
        return allIdle_.wait_until(lock, deadline, [this]
                                   { return queue_.empty() && busy_ == 0; });
    }

private:
    // Each worker thread runs this until the pool stops
    void workerLoop()
    {
        while (true)
        {
            std::optional<Job> job; // empty for now: "no job yet" without creating one
            {
                std::unique_lock<std::mutex> lock(mutex_);

                // 1. Sleep until there's a job or the pool is stopping
                workAvailable_.wait(lock, [this]
                                    { return stopping_ || !queue_.empty(); });

                // 2. Woken with nothing queued: we're stopping and there's no work left
                if (queue_.empty())
                {
                    return;
                }

                // 3. Take the front job out of the queue
                job.emplace(std::move(queue_.front()));
                queue_.pop();
                busy_++;
            } // the lock is released here, BEFORE the job runs

            // 4. Do the work with no lock held, so other workers keep going
            handler_(std::move(*job));

            // 5. Done: update the count, and tell shutdown if everything is idle
            {
                std::lock_guard<std::mutex> lock(mutex_);
                busy_--;
                if (busy_ == 0 && queue_.empty())
                {
                    allIdle_.notify_all();
                }
            }
        }
    }

    std::function<void(Job)> handler_;
    std::vector<std::thread> workers_;
    std::queue<Job> queue_;
    std::size_t maxQueued_;
    std::size_t busy_ = 0; // workers currently running a job
    bool stopping_ = false;
    std::mutex mutex_;                      // guards queue_, busy_, stopping_
    std::condition_variable workAvailable_; // "there's a job, or we're stopping"
    std::condition_variable allIdle_;       // "nothing queued and nothing running" (for shutdown)
};