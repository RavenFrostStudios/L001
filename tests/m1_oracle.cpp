// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include <charconv>
#include <cstdint>
#include <iostream>
#include <string_view>

namespace {

bool number(char* text, int& value) {
    std::string_view input(text);
    auto parsed = std::from_chars(input.data(), input.data() + input.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == input.data() + input.size();
}

int factorial(int n) {
    int result = 1;
    for (int k = 2; k <= n; ++k) result *= k;
    return result % 97;
}

int fibonacci(int n) {
    int a = 0, b = 1;
    for (int k = 0; k < n; ++k) {
        int next = a + b;
        a = b;
        b = next;
    }
    return a;
}

int gcd(int a, int b) {
    while (b != 0) {
        int remainder = a % b;
        a = b;
        b = remainder;
    }
    return a;
}

int odd_sum(int n) {
    int result = 0;
    for (int k = 0; k < n && k < 7; ++k)
        if (k % 2 != 0) result += k;
    return result;
}

int prime(int n) {
    if (n < 2) return 0;
    for (int divisor = 2; divisor * divisor <= n; ++divisor)
        if (n % divisor == 0) return 0;
    return 1;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 4) return 2;
    std::string_view operation(argv[1]);
    int a = 0, b = 0;
    if (!number(argv[2], a) || !number(argv[3], b)) return 2;
    if (operation == "factorial" && a >= 0 && a <= 8) std::cout << factorial(a);
    else if (operation == "fibonacci" && a >= 0 && a <= 12) std::cout << fibonacci(a);
    else if (operation == "gcd" && a >= 0 && a <= 200 && b >= 0 && b <= 200)
        std::cout << gcd(a, b);
    else if (operation == "odd_sum" && a >= 0 && a <= 15) std::cout << odd_sum(a);
    else if (operation == "prime" && a >= 0 && a <= 50) std::cout << prime(a);
    else if (operation == "i8_mul" && a >= -128 && a <= 127 && b >= -128 && b <= 127) {
        int product = a * b;
        if (product < -128 || product > 127) std::cout << "trap";
        else std::cout << product + 128;
    } else if ((operation == "i32_div" || operation == "i32_mod") &&
               a >= -100 && a <= 100 && b >= -100 && b <= 100) {
        if (b == 0) std::cout << "trap";
        else std::cout << (operation == "i32_div" ? a / b : a % b) + 128;
    } else if (operation == "u8_add" && a >= 0 && a <= 255 && b >= 0 && b <= 255) {
        int sum = a + b;
        if (sum > 255) std::cout << "trap";
        else std::cout << sum;
    } else if (operation == "u8_shl" && a >= 0 && a <= 255 && b >= 0 && b <= 9) {
        if (b >= 8) std::cout << "trap";
        else std::cout << ((a * (1 << b)) & 255);
    } else return 2;
    std::cout << '\n';
}
