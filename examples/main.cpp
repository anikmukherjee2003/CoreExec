#include <coreexec/coreexec.hpp>
#include <iostream>

int main() {
    coreexec::ThreadPool pool(2);
    auto result = pool.submit([](int n) { return n * n; }, 7);
    std::cout << result.get() << '\n';

    coreexec::ThreadPool stealing(4, coreexec::SchedulerType::WorkStealing);
    std::vector<int> data(103);
    coreexec::parallel_for(stealing, 0, data.size(), 16, [&](auto i) { data[i] = int(i); });
    auto total =
        coreexec::parallel_reduce(stealing, 0, data.size(), 16, 0, [&](auto i) { return data[i]; });

    coreexec::TaskGraph graph;
    int doubled = 0;
    auto first = graph.add([&] { doubled = 2 * total; });
    auto last = graph.add([&] { return doubled + 1; });
    graph.precede(first, last);
    auto values = graph.run(stealing);
    return values[last].get<int>() == 10507 ? 0 : 1;
}
