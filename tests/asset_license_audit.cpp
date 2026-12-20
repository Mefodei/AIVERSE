#include "engine/data/AssetLicenses.h"
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    std::cout << aiverse::licenses::audit(argv[1], true).dump(-1) << '\n';
}
