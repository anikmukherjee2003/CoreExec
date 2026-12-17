#include <coreexec/coreexec.hpp>
#include <iostream>

int main() {
    coreexec::ThreadPool pool(2);
    auto result = pool.submit([](int n) { return n * n; }, 7);
    std::cout << result.get() << '\n';
}
