#include <algorithm>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>
#include <vector>

#include "options.hpp"
#include "partition_command.hpp"

int main(int argc, char** argv) {
    using namespace hedgestream::app;

    const std::vector<std::string> args(argv + 1, argv + argc);
    const auto is_help = [](const std::string& arg) { return arg == "-h" || arg == "--help"; };
    if (std::any_of(args.begin(), args.end(), is_help)) {
        std::cout << usage(argv[0]);
        return EXIT_SUCCESS;
    }
    try {
        run_partition(parse_partition_options(args));
        return EXIT_SUCCESS;
    } catch (const UsageError& error) {
        std::cerr << "Error: " << error.what() << "\n\n" << usage(argv[0]);
    } catch (const std::exception& error) {
        std::cerr << "Error: " << error.what() << "\n";
    }
    return EXIT_FAILURE;
}
