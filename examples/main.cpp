#include <coreexec/coreexec.hpp>
#include <iostream>

int main() {
    using namespace std;

    coreexec::ThreadPool pool(2);
    auto result = pool.submit([](int n) { return n * n; }, 7);
    cout << result.get() << '\n';
}
