// t2 -- generic glibc C++ dynamic app: libstdc++ + libm + libgcc_s + libc.
#include <iostream>
#include <vector>
#include <cmath>
int main()
{
    std::vector<int> v{1, 2, 3};
    std::cout << "T2 C++ app: sum=" << (v[0] + v[1] + v[2]) << " sqrt(16)=" << std::sqrt(16.0) << std::endl;
    return 0;
}
