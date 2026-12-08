#include <cassert>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "options.h"

// What one call to parseArguments produced: the options, and anything it wrote to std::cerr
struct ParseResult
{
    std::optional<ServerOptions> options;
    std::string errors;
};

// Runs parseArguments as if the server had been started as "server <args...>".
// std::cerr is redirected into a string for the duration of the call, so the tests can
// check the error message and the test output stays clean.
ParseResult parse(std::vector<const char *> args)
{
    args.insert(args.begin(), "server"); // argv[0] is always the program's name

    std::ostringstream captured;
    std::streambuf *original = std::cerr.rdbuf(captured.rdbuf());
    std::optional<ServerOptions> options = parseArguments(static_cast<int>(args.size()), args.data());
    std::cerr.rdbuf(original);

    return {options, captured.str()};
}

bool contains(const std::string &text, const std::string &part)
{
    return text.find(part) != std::string::npos;
}

void testDefaults()
{
    ParseResult result = parse({});
    assert(result.options);
    assert(result.options->port == 8080);
    assert(result.options->root == "public");
    assert(!result.options->showHelp);
    assert(result.errors.empty());
}

void testValidPorts()
{
    for (const char *port : {"1", "80", "8080", "9000", "65535"})
    {
        ParseResult result = parse({"--port", port});
        assert(result.options);
        assert(result.options->port == std::stoi(port));
        assert(result.errors.empty()); // success prints nothing
    }
}

void testInvalidPorts()
{
    const std::vector<const char *> invalid = {
        "0",      // below the range
        "65536",  // one past the largest 16-bit port
        "70000",  // far past it
        "-5",     // a valid int, not a valid port
        "80abc",  // digits followed by junk: std::stoi would have accepted this as 80
        "abc",    // no digits at all
        "",       // empty
        " 80",    // leading space
        "80 ",    // trailing space
        "+80",    // explicit plus sign
        "8.0",    // not a whole number
        "99999999999999999999", // too big for an int
    };
    for (const char *port : invalid)
    {
        ParseResult result = parse({"--port", port});
        assert(!result.options);
        assert(contains(result.errors, "Invalid port"));
    }
}

void testRoot()
{
    ParseResult result = parse({"--root", "../stream-site/public"});
    assert(result.options);
    assert(result.options->root == "../stream-site/public");
    assert(result.options->port == 8080); // untouched options keep their defaults

    // A folder name with spaces arrives as one argument, and stays one
    assert(parse({"--root", "my site"}).options->root == "my site");
}

void testBothOptionsInEitherOrder()
{
    ParseResult first = parse({"--port", "9001", "--root", "site"});
    ParseResult second = parse({"--root", "site", "--port", "9001"});
    for (const ParseResult &result : {first, second})
    {
        assert(result.options);
        assert(result.options->port == 9001);
        assert(result.options->root == "site");
    }
}

void testRepeatedOptionLastOneWins()
{
    ParseResult result = parse({"--port", "9001", "--port", "9002", "--root", "a", "--root", "b"});
    assert(result.options);
    assert(result.options->port == 9002);
    assert(result.options->root == "b");
}

void testMissingValues()
{
    for (const char *option : {"--port", "--root"})
    {
        ParseResult result = parse({option}); // the option is the last argument
        assert(!result.options);
        assert(contains(result.errors, "Missing value"));
        assert(contains(result.errors, option)); // the message says which option
    }

    // Also when it's last after other valid options
    assert(!parse({"--root", "site", "--port"}).options);
}

void testUnknownOptions()
{
    for (const char *option : {"--prot", "-p", "port", "--PORT", "--help=yes", "extra"})
    {
        ParseResult result = parse({option});
        assert(!result.options);
        assert(contains(result.errors, "Unknown option"));
        assert(contains(result.errors, option)); // the message names the bad option
    }

    // An unknown option anywhere rejects the whole command line
    assert(!parse({"--port", "9001", "--verbose"}).options);
}

void testHelp()
{
    ParseResult result = parse({"--help"});
    assert(result.options);
    assert(result.options->showHelp);

    // --help with other valid options is fine; main() prints the usage and exits
    assert(parse({"--port", "9001", "--help"}).options->showHelp);

    // But a mistake elsewhere is still reported, so the user sees what was wrong
    assert(!parse({"--help", "--prot"}).options);
}

void testUsageTextListsEveryOption()
{
    const std::string usage = usageText();
    assert(contains(usage, "--port"));
    assert(contains(usage, "--root"));
    assert(contains(usage, "--help"));
    assert(contains(usage, "8080"));   // the default port
    assert(contains(usage, "public")); // the default folder
}

int main()
{
    testDefaults();
    testValidPorts();
    testInvalidPorts();
    testRoot();
    testBothOptionsInEitherOrder();
    testRepeatedOptionLastOneWins();
    testMissingValues();
    testUnknownOptions();
    testHelp();
    testUsageTextListsEveryOption();

    std::cout << "All tests passed!" << std::endl;
    return 0;
}
