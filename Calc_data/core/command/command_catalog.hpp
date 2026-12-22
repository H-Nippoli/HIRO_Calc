#pragma once

#include <string_view>
#include <vector>

struct CommandDescription {
    std::string_view name;
    std::string_view signature;
    std::string_view purpose;
};

const std::vector<CommandDescription> &commandCatalog();
