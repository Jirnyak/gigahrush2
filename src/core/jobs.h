#pragma once

#include <cstddef>
#include <thread>
#include <vector>

namespace giga {

// body зовут параллельно: пишет лишь память своего i, иначе гонка и бейк не бит-идентичен
template <class F>
void parallel_for(int n, F body, int threads = 0) {
    if (n <= 0) return;

    int hw = static_cast<int>(std::thread::hardware_concurrency());
    if (hw < 1) hw = 1;
    int t = threads > 0 ? threads : hw;
    if (t > n) t = n;

    if (t <= 1) {
        for (int i = 0; i < n; ++i) body(i);
        return;
    }

    const int chunk = (n + t - 1) / t; // ceil, so the last worker may be shorter
    std::vector<std::thread> pool;
    pool.reserve(static_cast<std::size_t>(t));
    for (int w = 0; w < t; ++w) {
        const int lo = w * chunk;
        int hi = lo + chunk;
        if (hi > n) hi = n;
        if (lo >= hi) break; // n not divisible: trailing workers own nothing
        pool.emplace_back([lo, hi, &body] {
            for (int i = lo; i < hi; ++i) body(i);
        });
    }
    for (std::thread& th : pool) th.join();
}

} // namespace giga
