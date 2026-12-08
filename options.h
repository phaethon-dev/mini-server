#pragma once
#include <optional>
#include <string>

struct ServerOptions
{
    int port = 8080;
    std::string root = "public";
    bool showHelp = false;
};

// Returns the options, or std::nullopt if the arguments are invalid (error printed to std::cerr)
std::optional<ServerOptions> parseArguments(int argc, const char *const argv[]);

// The usage text printed by --help and after errors
std::string usageText();