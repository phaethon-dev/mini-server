#include <atomic>
#include <cassert>
#include <chrono>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "thread_pool.h"

using namespace std::chrono;

// Waits until `condition` is true, checking every millisecond, for at most `limit`.
// Returns whether it became true. Tests use it instead of fixed sleeps, so they are
// fast on a quick machine and still pass on a slow one (or under ThreadSanitizer).
bool waitFor(const std::function<bool()> &condition, milliseconds limit = milliseconds(5000))
{
    const auto deadline = steady_clock::now() + limit;
    while (!condition())
    {
        if (steady_clock::now() >= deadline)
        {
            return false;
        }
        std::this_thread::sleep_for(milliseconds(1));
    }
    return true;
}

// How long `action` takes, in milliseconds
double millisecondsFor(const std::function<void()> &action)
{
    const auto start = steady_clock::now();
    action();
    return duration<double, std::milli>(steady_clock::now() - start).count();
}

void testEveryJobRunsExactlyOnce()
{
    const int jobs = 500;
    std::vector<int> timesRun(jobs, 0);
    std::mutex timesRunMutex;
    {
        ThreadPool<int> pool(4, jobs, [&](int id)
                             {
            std::lock_guard<std::mutex> lock(timesRunMutex);
            timesRun[id]++; });
        for (int id = 0; id < jobs; id++)
        {
            assert(pool.submit(id)); // the queue is big enough for all of them
        }
    } // the destructor lets the workers finish everything queued, then joins them

    for (int id = 0; id < jobs; id++)
    {
        assert(timesRun[id] == 1); // none lost, none run twice
    }
}

void testWorkersRunInParallel()
{
    // Each job waits until all four have started. That can only happen if four
    // different workers are running at the same moment.
    std::atomic<int> started{0};
    std::atomic<int> sawAllFour{0};
    {
        ThreadPool<int> pool(4, 10, [&](int)
                             {
            started++;
            if (waitFor([&] { return started.load() == 4; }))
            {
                sawAllFour++;
            } });
        for (int i = 0; i < 4; i++)
        {
            assert(pool.submit(i));
        }
    }
    assert(sawAllFour == 4);
}

void testFullQueueRefusesJobs()
{
    // Two workers, room for three waiting jobs. Jobs block until `release` is set,
    // so the pool can be filled up on purpose.
    std::atomic<bool> release{false};
    std::atomic<int> started{0};
    std::atomic<int> finished{0};
    {
        ThreadPool<int> pool(2, 3, [&](int)
                             {
            started++;
            waitFor([&] { return release.load(); });
            finished++; });

        assert(pool.submit(1));
        assert(pool.submit(2));
        assert(waitFor([&] { return started.load() == 2; })); // both workers are now busy

        assert(pool.submit(3)); // waiting jobs: 1
        assert(pool.submit(4)); // 2
        assert(pool.submit(5)); // 3, the queue is full
        assert(!pool.submit(6)); // refused
        assert(!pool.submit(7)); // still refused

        release = true; // let everything finish
        assert(waitFor([&] { return finished.load() == 5; }));

        // With the queue empty again, new jobs are accepted
        assert(pool.submit(8));
    }
    assert(finished == 6); // the five accepted earlier plus job 8; jobs 6 and 7 never ran
}

void testMoveOnlyJobs()
{
    // A std::unique_ptr, like a Socket, can be moved but not copied. The pool must
    // move jobs all the way from submit() to the handler without copying them.
    std::atomic<int> total{0};
    {
        ThreadPool<std::unique_ptr<int>> pool(2, 10, [&](std::unique_ptr<int> value)
                                              { total += *value; });
        assert(pool.submit(std::make_unique<int>(40)));
        assert(pool.submit(std::make_unique<int>(2)));
    }
    assert(total == 42);
}

void testShutdownFinishesQueuedJobs()
{
    // Jobs already accepted when shutdown starts are still run, not dropped
    std::atomic<int> ran{0};
    ThreadPool<int> pool(2, 100, [&](int)
                         {
        std::this_thread::sleep_for(milliseconds(2));
        ran++; });
    for (int i = 0; i < 40; i++)
    {
        assert(pool.submit(i));
    }
    bool finished = false;
    const double ms = millisecondsFor([&]
                                      { finished = pool.shutdown(steady_clock::now() + seconds(10)); });
    assert(finished);
    assert(ran == 40);
    // The jobs take about 40 ms in total. Returning near the 10 s deadline instead would
    // mean shutdown was never woken when the work ran out, and only noticed when time
    // was up (wait_until checks the condition once more at the deadline, so it still
    // returns true).
    assert(ms < 5000);
}

void testSubmitAfterShutdownIsRefused()
{
    std::atomic<int> ran{0};
    ThreadPool<int> pool(2, 10, [&](int)
                         { ran++; });
    assert(pool.shutdown(steady_clock::now() + seconds(10)));
    assert(!pool.submit(1));
    assert(!pool.submit(2));
    assert(ran == 0);
}

void testIdlePoolShutsDownQuickly()
{
    ThreadPool<int> pool(4, 10, [](int) {});
    bool finished = false;
    const double ms = millisecondsFor([&]
                                      { finished = pool.shutdown(steady_clock::now() + seconds(10)); });
    assert(finished);
    assert(ms < 1000); // nothing to wait for; in practice well under a millisecond
}

void testShutdownGivesUpAtTheDeadline()
{
    // A job that never finishes on its own, like a very slow client
    std::atomic<bool> release{false};
    std::atomic<bool> started{false};
    ThreadPool<int> pool(1, 10, [&](int)
                         {
        started = true;
        waitFor([&] { return release.load(); }, milliseconds(60000)); });
    assert(pool.submit(1));
    assert(waitFor([&] { return started.load(); }));

    bool finished = true;
    const double ms = millisecondsFor([&]
                                      { finished = pool.shutdown(steady_clock::now() + milliseconds(300)); });
    assert(!finished);   // the job was still running at the deadline
    assert(ms >= 250);   // it really waited for the deadline...
    assert(ms < 3000);   // ...and did not wait for the job

    release = true; // let the job end, so the destructor can join its worker
}

int main()
{
    testEveryJobRunsExactlyOnce();
    testWorkersRunInParallel();
    testFullQueueRefusesJobs();
    testMoveOnlyJobs();
    testShutdownFinishesQueuedJobs();
    testSubmitAfterShutdownIsRefused();
    testIdlePoolShutsDownQuickly();
    testShutdownGivesUpAtTheDeadline();

    std::cout << "All tests passed!" << std::endl;
    return 0;
}
