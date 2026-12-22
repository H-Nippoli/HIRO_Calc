#pragma once

#include <string>
#include <vector>

#include "token.hpp"

std::vector<Token> tokenize(const std::string &expression, bool preserveIdentifiers = false,
                            const std::vector<std::string> &knownNames = {});
