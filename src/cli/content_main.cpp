#include "cli/content_commands.h"

#include <iostream>
#include <string_view>
#include <vector>

int main(int argc, char** argv)
{
    const std::vector<std::string_view> arguments(argv + (argc > 0 ? 1 : 0), argv + argc);
    return rerevved::tools::RunContentCommand(arguments, std::cout, std::cerr);
}
