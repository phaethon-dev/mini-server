#include "options.h"
#include <cstring>
#include <charconv>
#include <iostream>

std::optional<ServerOptions> parseArguments(int argc, const char *const argv[])
{
    ServerOptions options;
    // Start from 1 to skip the program name
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--help") == 0)
        {
            options.showHelp = true;
        }
        else if (std::strcmp(argv[i], "--port") == 0)
        {
            // Ensure there's a next argument for the port value
            if (i + 1 < argc)
            {
                // Validate the port number range
                const char *text = argv[i + 1];
                const char *end = text + std::strlen(text);
                auto [stoppedAt, error] = std::from_chars(text, end, options.port);
                if (error != std::errc{} || stoppedAt != end || options.port < 1 || options.port > 65535)
                {
                    std::cerr << "Invalid port '" << text << "': expected a number from 1 to 65535\n";
                    return std::nullopt;
                }
                ++i;
            }
            else
            {
                std::cerr << "Missing value after '" << argv[i] << "'\n";
                return std::nullopt;
            }
        }
        else if (std::strcmp(argv[i], "--root") == 0)
        {
            if (i + 1 < argc)
            {
                options.root = argv[i + 1];
                ++i;
            }
            else
            {
                std::cerr << "Missing value after '" << argv[i] << "'\n";
                return std::nullopt;
            }
        }
        else
        {
            std::cerr << "Unknown option '" << argv[i] << "'\n";
            return std::nullopt;
        }
    }
    return options;
}

std::string usageText()
{
    return "Usage: server [--port N] [--root FOLDER]\n"
           "  --port N        port to listen on, 1-65535 (default 8080)\n"
           "  --root FOLDER   folder to serve (default public)\n"
           "  --help          show this text\n";
}