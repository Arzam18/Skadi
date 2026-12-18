#include "skadi/uci.hpp"

#include <exception>
#include <iostream>

int main() {
    try {
        skadi::UciInterface engine;
        engine.loop();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Skadi fatal error: " << e.what() << '\n';
        return 1;
    }
}
