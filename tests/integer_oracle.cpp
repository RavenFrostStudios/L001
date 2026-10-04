// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include <cstdint>
#include <iostream>
#include <string>

using wide = __int128_t;

static wide number(const char* text) {
    bool negative = *text == '-';
    if (negative) ++text;
    wide result = 0;
    while (*text) result = result * 10 + (*text++ - '0');
    return negative ? -result : result;
}

int main(int argc, char** argv) {
    if (argc != 6) return 2;
    unsigned bits = static_cast<unsigned>(std::stoul(argv[1]));
    bool is_signed = std::string(argv[2]) == "signed";
    std::string op = argv[3];
    wide a = number(argv[4]), b = number(argv[5]);
    wide modulus = wide{1} << bits;
    wide low = is_signed ? -(wide{1} << (bits - 1)) : 0;
    wide high = is_signed ? (wide{1} << (bits - 1)) - 1 : modulus - 1;
    bool trap = false;
    wide result = 0;
    if (op == "add" || op == "wrap_add") result = a + b;
    else if (op == "sub" || op == "wrap_sub") result = a - b;
    else if (op == "mul" || op == "wrap_mul") result = a * b;
    else if (op == "neg") result = -a;
    else if (op == "div" || op == "mod") {
        if (b == 0 || (is_signed && a == low && b == -1)) trap = true;
        else result = op == "div" ? a / b : a % b;
    } else if (op == "shl" || op == "shr") {
        if (b < 0 || b >= bits) trap = true;
        else result = op == "shl" ? a << static_cast<unsigned>(b) : a >> static_cast<unsigned>(b);
    } else if (op == "and") result = a & b;
    else if (op == "or") result = a | b;
    else if (op == "xor") result = a ^ b;
    else if (op == "not") result = (modulus - 1) ^ a;
    else return 2;
    if (op.starts_with("wrap_")) {
        result %= modulus;
        if (result < 0) result += modulus;
        if (is_signed && result > high) result -= modulus;
    } else if (result < low || result > high) trap = true;
    if (!trap && (result < INT32_MIN || result > INT32_MAX)) trap = true;
    if (trap) std::cout << "trap\n";
    else std::cout << static_cast<unsigned>(static_cast<uint8_t>(result)) << '\n';
}
