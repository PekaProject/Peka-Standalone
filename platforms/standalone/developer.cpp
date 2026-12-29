#include "developer.h"
#include "session.h"
#include <algorithm>
#include <charconv>
#include <csignal>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string_view>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace dev {
using namespace std::string_view_literals;

static constexpr auto help = R"(Peka Developer Tools
  Peka run program.d2 [--resource [ID=]FILE] [--frames N]
  Peka boot [Test.peka | disk.img] [--shell | --install]
  Peka exec "COMMAND" [--usb DIR]
  Peka shell ["COMMAND" ...] [--disk FILE]
  Peka debug [program.d2 | Test.peka | disk.img]
  Peka profile [IMAGE] [--frames N] [--warmup N] [--exact] [--top N]
  Peka ps | inspect [--pid N] | devices
  Peka screenshot FILE.png [--screen 0|1]
  Peka dump FILE.bin [--pid N] [--address N] [--size N]
  Peka --stdio [--profile Test.peka | --disk disk.img]

  --json                      One JSON response
  --stdio                     Paused JSON Lines session, one reply per command
  --headless                  Default for all commands above
  --profile DIR [--resume]    Boot a copy of a computer, optionally from sleep
  --write                     Explicitly work on the original --profile
  --disk FILE | --install     Boot a D2B1 disk copy or the bundled installer
  --usb DIR                   Read-only guest folder (up to two)
  --mode auto|ref             D2 executor (default auto)
  --listing FILE              d2cc symbols (default program.lst for program.d2)
  --break ADDRESS             Stop before a function, file:line or functionID:PC
  --until CONDITION           ready, desktop, prompt, frame, sleep, output or halt
  --limit N --timeout SEC     Per run, 200000000 guest units and 30 host seconds
  --dump-on-fault[=DIR]       Save a new report directory on fault or limit
  --screenshot FILE.png       Capture the last frame
  --trace                     Keep recent port calls

Without a command Peka opens the graphical desktop.
)";

static constexpr auto commands = R"(run | continue | wait [ready|desktop|prompt|sleep|frame|halt]
break LOCATION | clear | watch ADDRESS [SIZE] | step [N] | next | finish
ps | inspect [PID] | where [PID] | disasm [PID] | read ADDRESS [SIZE]
dump FILE [ADDRESS SIZE] | screenshot FILE | bundle DIR | symbols FILE [PID]
devices | trace on|off | profile sample|exact|off | report [N] | status | info
exec COMMAND | console | text STRING | key NAME [down|up] | release
click X Y [BUTTONS] | mouse X Y BUTTONS [WHEEL] | power | reset [shell]
insert FILE | eject | save Test.peka | quit
Enter a JSON object for named arguments. Addresses accept decimal or 0x in the terminal.
)";

static constexpr std::string_view names[] = {
    "run",     "boot",       "exec", "shell",      "debug",   "profile", "ps",     "inspect",
    "devices", "screenshot", "dump", "--headless", "--stdio", "-h",      "--help", "--version"};

bool requested(int argc, char** argv) {
    return argc > 1 && std::find(std::begin(names), std::end(names), argv[1]) != std::end(names);
}

struct Options {
    Launch launch;
    std::string command, breakpoint;
    std::vector<std::string> lines;
    Json run = {{"cmd", "run"}};
    Json action = Json::object();
    fs::path picture, report;
    int warmup = 0, top = 15;
    bool stdio = false, json = false, onFault = false, exact = false;
};

static int64_t number(std::string_view text, int64_t max = 1000000000000LL, int64_t min = 0) {
    auto field = text;
    int base = 10;
    if (text.starts_with("0x") || text.starts_with("0X")) {
        text.remove_prefix(2);
        base = 16;
    }
    int64_t value = 0;
    auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(), end, value, base);
    if (result.ec != std::errc{} || result.ptr != end || value < min || value > max)
        throw std::runtime_error("Invalid number: " + std::string(field));
    return value;
}

static Options parse(int argc, char** argv) {
    Options opts;
    auto& config = opts.launch;
    auto& cmd = opts.command;
    cmd = argv[1];
    if (cmd == "--stdio" || cmd == "--headless") cmd = "boot";
    std::vector<std::string> args;
    for (int i = cmd == argv[1] ? 2 : 1; i < argc; ++i) {
        std::string flag = argv[i];
        auto next = [&]() -> std::string {
            if (++i >= argc || !*argv[i]) throw std::runtime_error("Missing value for " + flag);
            return argv[i];
        };
        if (flag == "--headless") continue;
        if (flag == "--stdio")
            opts.stdio = true;
        else if (flag == "--json")
            opts.json = true;
        else if (flag == "--write")
            config.write = true;
        else if (flag == "--resume")
            config.resume = true;
        else if (flag == "--install")
            config.install = true;
        else if (flag == "--shell" || flag == "--shift") {
            config.settings["shift"] = true;
            if (flag == "--shift") config.settings["shellMask"] = 256;
        }
        else if (flag == "--mode")
            config.settings["mode"] = next();
        else if (flag == "--trace")
            config.settings["trace"] = true;
        else if (flag == "--profile")
            config.profile = pathOf(next());
        else if (flag == "--disk")
            config.disk = pathOf(next());
        else if (flag == "--usb")
            config.usb.push_back(pathOf(next()));
        else if (flag == "--listing")
            config.symbols.push_back(pathOf(next()));
        else if (flag == "--limit")
            config.settings["limit"] = number(next(), 1000000000000LL, 1);
        else if (flag == "--timeout") {
            auto seconds = Json::parse(next(), nullptr, false);
            if (!seconds.is_number() || seconds <= 0 || seconds > 3600)
                throw std::runtime_error("Choose a timeout in (0, 3600] seconds");
            config.settings["timeout"] = seconds;
        } else if (flag == "--break")
            opts.breakpoint = next();
        else if (flag == "--frames")
            opts.run["frames"] = number(next(), 10000000, 1);
        else if (flag == "--until")
            opts.run["until"] = next();
        else if (flag == "--exact")
            opts.exact = true;
        else if (flag == "--warmup")
            opts.warmup = int(number(next(), 10000000));
        else if (flag == "--top")
            opts.top = int(number(next(), 256, 1));
        else if (flag == "--screen")
            opts.action["screen"] = number(next(), 1);
        else if (flag == "--pid")
            opts.action["pid"] = number(next(), 16);
        else if (flag == "--address")
            opts.action["address"] = number(next());
        else if (flag == "--size")
            opts.action["size"] = number(next());
        else if (flag == "--screenshot")
            opts.picture = pathOf(next());
        else if (flag == "--dump-on-fault")
            opts.onFault = true;
        else if (flag.starts_with("--dump-on-fault=")) {
            opts.report = pathOf(flag.substr("--dump-on-fault="sv.size()));
            opts.onFault = true;
        } else if (flag == "--resource") {
            auto value = next();
            auto split = value.find('=');
            int id = split == std::string::npos ? 0 : int(number(value.substr(0, split), 65535));
            auto path = split == std::string::npos ? value : value.substr(split + 1);
            if (path.empty() || !config.resources.emplace(id, pathOf(path)).second)
                throw std::runtime_error("Expected a file and an unused resource ID");
        } else if (flag.starts_with("-"))
            throw std::runtime_error("Unknown flag: " + flag);
        else
            args.push_back(flag);
    }
    if (cmd == "shell") {
        if (opts.stdio || opts.json || config.install)
            throw std::runtime_error("Use exec --json or --stdio for automation");
        if (config.disk.empty() && !config.resume) config.settings["shift"] = true;
        opts.lines.swap(args);
    }
    if (args.size() > 1) throw std::runtime_error("Expected at most one argument after " + cmd);
    if (cmd == "screenshot" || cmd == "dump" || cmd == "exec" || cmd == "run") {
        if (args.empty()) throw std::runtime_error("Missing argument for " + cmd);
    }
    opts.action["cmd"] = cmd;
    if (cmd == "exec") {
        opts.run["cmd"] = "exec";
        opts.run["text"] = args.front();
        if (!config.resume) config.settings["shift"] = true;
    } else if (cmd == "screenshot" || cmd == "dump")
        opts.action["path"] = args.front();
    else if (!args.empty()) {
        auto path = pathOf(args.front());
        if (fs::is_directory(path)) {
            if (!config.profile.empty()) throw std::runtime_error("Choose one computer profile");
            config.profile = path;
        } else if (path.extension() == ".img" || cmd == "boot") {
            if (!config.disk.empty()) throw std::runtime_error("Choose one disk image");
            config.disk = path;
        } else
            config.program = path;
    }
    if (config.settings["mode"] != "auto" && config.settings["mode"] != "ref")
        throw std::runtime_error("Expected --mode auto or ref");
    if (opts.onFault || opts.stdio || cmd == "debug") config.settings["trace"] = true;
    if (config.usb.size() > 2) throw std::runtime_error("At most two USB folders");
    if (config.symbols.size() > 32) throw std::runtime_error("At most 32 listings");
    if (int(!config.profile.empty()) + !config.disk.empty() + !config.program.empty() + config.install > 1)
        throw std::runtime_error("Choose one computer, image or installer");
    if ((config.write || config.resume) && config.profile.empty())
        throw std::runtime_error("--write and --resume require a computer profile");
    if (config.resume && config.settings.value("shift", false))
        throw std::runtime_error("Cannot change boot keys while resuming");
    if (!config.program.empty()) {
        if (config.settings.value("shift", false)) throw std::runtime_error("Use --shell with a boot disk");
        if (!config.usb.empty()) throw std::runtime_error("Use --resource for a direct D2 program");
        if (config.symbols.empty()) {
            auto path = config.program;
            path.replace_extension(".lst");
            if (path != config.program && fs::is_regular_file(path)) config.symbols.push_back(path);
        }
    } else {
        if (!config.resources.empty()) throw std::runtime_error("--resource requires a D2 program");
        if (cmd != "exec" && cmd != "run" && !opts.run.contains("until") && !opts.run.contains("frames")) {
            if (cmd == "profile")
                opts.run["frames"] = 120;
            else if (config.resume)
                opts.run["cmd"] = "status";
            else if (config.settings.value("shift", false))
                opts.run["until"] = "prompt";
            else if (config.disk.empty() && config.profile.empty())
                opts.run["until"] = media().boot;
            else
                opts.run["until"] = "ready";
        }
    }
    if (opts.stdio && opts.json) throw std::runtime_error("Use either --json or --stdio");
    if (opts.stdio && cmd != "boot" && cmd != "run" && cmd != "debug")
        throw std::runtime_error("Start with --stdio, then send the command over stdin");
    if (opts.action.contains("pid") && cmd != "inspect" && cmd != "dump")
        throw std::runtime_error("Use --pid with inspect or dump");
    if (cmd != "dump" && (opts.action.contains("address") || opts.action.contains("size")))
        throw std::runtime_error("Use --address and --size with dump");
    if (opts.action.contains("screen") && cmd != "screenshot" && opts.picture.empty())
        throw std::runtime_error("Use --screen with a screenshot");
    if (cmd == "debug" && opts.json) throw std::runtime_error("Use debug --stdio for a JSON session");
    if (cmd != "profile" && (opts.warmup || opts.exact))
        throw std::runtime_error("Use --warmup or --exact with profile");
    return opts;
}

// The text debugger and JSON clients use the same commands.
static Json command(const std::string& line) {
    std::istringstream input(line);
    if ((input >> std::ws).peek() == '{') return Json::parse(line);
    std::string cmd, arg;
    input >> cmd;
    Json request = {{"cmd", cmd}};
    auto numeric = [&](const char* key, int64_t min = 0) {
        if (input >> arg) request[key] = number(arg, 1000000000000LL, min);
    };
    if (cmd == "exec" || cmd == "text" || cmd == "break") {
        std::getline(input >> std::ws, arg);
        request[cmd == "break" ? "where" : "text"] = arg;
    } else if (cmd == "continue" || cmd == "run" || cmd == "wait") {
        if (input >> arg) request["until"] = arg;
    } else if (cmd == "reset") {
        if (input >> arg) {
            if (arg != "shell") throw std::runtime_error("Expected reset or reset shell");
            request["shell"] = true;
        }
    } else if (cmd == "step")
        numeric("count");
    else if (cmd == "key") {
        if (input >> std::quoted(arg)) request["name"] = arg;
        if (input >> arg) {
            if (arg != "up" && arg != "down") throw std::runtime_error("Expected up or down");
            request["down"] = arg == "down";
        }
    } else if (cmd == "mouse" || cmd == "click") {
        numeric("x", -32768);
        numeric("y", -32768);
        numeric("buttons");
        numeric("wheel", -32768);
    } else if (cmd == "read" || cmd == "watch" || cmd == "dump") {
        if (cmd == "dump" && input >> std::quoted(arg)) request["path"] = arg;
        numeric("address");
        numeric("size");
        numeric("pid");
    } else if (cmd == "screenshot" || cmd == "bundle" || cmd == "symbols" || cmd == "insert" ||
               cmd == "save") {
        if (input >> std::quoted(arg)) request["path"] = arg;
        if (cmd == "symbols") numeric("pid");
        if (cmd == "screenshot") numeric("screen");
    } else if (cmd == "profile") {
        if (input >> arg) request["mode"] = arg;
    } else if (cmd == "trace") {
        if (input >> arg) {
            if (arg != "on" && arg != "off") throw std::runtime_error("Expected trace on or trace off");
            request["enabled"] = arg == "on";
        }
    } else if (cmd == "report")
        numeric("top");
    else if (cmd == "inspect" || cmd == "disasm" || cmd == "clear" || cmd == "where" || cmd == "finish" ||
             cmd == "next")
        numeric("pid");
    if (input >> arg) throw std::runtime_error("Unexpected argument: " + arg);
    return request;
}

// A guest program may send terminal escape sequences over the serial port.
static std::string printable(std::string text) {
    for (char& ch : text) {
        if ((static_cast<unsigned char>(ch) < 32 && ch != '\n' && ch != '\t') || ch == 127) ch = '?';
    }
    return text;
}

static std::string location(const Json& item) {
    auto number = std::to_string(item.at("func").get<int>()) + ":" + std::to_string(item.at("pc").get<int>());
    return printable(item.value("name", "") + " [" + number + "] " + item.value("op", "") + "  " +
                     item.value("source", ""));
}

static void profile(const Json& data) {
    std::cout << data.at("mode").get<std::string>() << "  " << data.at("steps") << " D2 units  "
              << data.at("ioCost") << " I/O  " << data.at("frames") << " frames  " << std::fixed
              << std::setprecision(3) << data.at("ms").get<double>() << " ms host\n";
    if (data.contains("medianMs"))
        std::cout << "Frame median " << data.at("medianMs").get<double>() << " ms  p95 "
                  << data.at("p95Ms").get<double>() << " ms\n";
    for (auto& row : data.at("processes")) {
        std::cout << "PID " << row.at("pid") << "  " << printable(row.at("name").get<std::string>()) << "  "
                  << row.at("steps") << " units\n";
        for (auto& fn : row.at("functions")) {
            std::cout << std::setw(7) << std::setprecision(2) << fn.at("percent").get<double>() << "%  "
                      << std::setw(12) << fn.at("steps").get<uint64_t>() << "  "
                      << printable(fn.value("name", "#" + encode(fn.at("func"))));
            if (!fn.at("lines").empty()) {
                auto& line = fn.at("lines").front();
                std::cout << "  " << printable(line.value("source", "pc " + encode(line.at("pc")))) << "  "
                          << line.at("steps");
            }
            std::cout << "\n";
        }
    }
    for (auto& port : data.at("ports"))
        std::cout << "Port " << port.at("port") << "  " << port.value("name", "") << "  " << port.at("calls")
                  << " calls  " << port.at("ms").get<double>() << " ms\n";
}

static void show(const Json& result) {
    if (result.contains("profile"))
        profile(result.at("profile"));
    else if (result.contains("ports"))
        profile(result);
    else if (result.contains("processes")) {
        std::cout << "    PID Name                 State      RAM (B)  D2 units\n";
        for (auto& p : result.at("processes"))
            std::cout << (p.at("active") == true ? "  *" : "   ") << std::setw(4) << p.at("pid").get<int>()
                      << " " << std::left << std::setw(20) << printable(p.at("name").get<std::string>())
                      << " " << std::setw(9) << p.at("status").get<std::string>() << std::right
                      << std::setw(9) << p.at("ram").get<int>() << "  " << p.at("steps") << "\n";
    } else if (result.contains("stack")) {
        for (auto& frame : result.at("stack"))
            std::cout << location(frame) << "\n    " << frame.at("types").get<std::string>() << " "
                      << frame.at("regs") << "\n";
    } else if (result.contains("instructions")) {
        for (auto& item : result.at("instructions"))
            std::cout << (item.at("current") == true ? "> " : "  ") << location(item) << "\n";
    } else if (result.contains("console"))
        std::cout << printable(result.at("console").get<std::string>()) << "\n";
    else if (result.contains("help"))
        std::cout << commands;
    else if (result.contains("func"))
        std::cout << location(result) << "\n";
    else if (!result.contains("where"))
        std::cout << encode(result, 2) << "\n";
    if (result.contains("where")) {
        auto& pos = result.at("where");
        std::cout << result.at("state").get<std::string>();
        if (result.contains("value")) std::cout << " " << result.at("value");
        std::cout << "  PID " << pos.at("pid") << "  " << location(pos) << "\n"
                  << result.at("steps") << " D2 units  " << result.at("cost") << " total  "
                  << result.at("frames") << " frames\n";
        if (result.contains("watch")) std::cout << "watch " << result.at("watch") << "\n";
        if (result.contains("bundle")) std::cout << result.at("bundle").at("path").get<std::string>() << "\n";
    }
    std::cout.flush();
}

static int status(const Json& result) {
    auto state = result.value("state", "");
    if (state == "limit" || state == "timeout") return 124;
    if (state == "interrupted") return 130;
    if (state == "fault") return 1;
    if (state == "halt" && result.value("value", 0) != 0) return 1;
    return 0;
}

static Json response(Json result) {
    Json reply = {{"ok", status(result) == 0}};
    if (!reply.at("ok").get<bool>()) reply["error"] = result.at("state");
    reply["result"] = std::move(result);
    return reply;
}

static Json perform(Session& session, const Options& opts, const Json& request) {
    auto result = session.request(request);
    if (opts.onFault && result.contains("spent") &&
        (result.value("state", "") == "fault" || status(result) == 124)) {
        auto path = opts.report;
        if (path.empty()) path = "peka-report-" + std::to_string(SDL_GetTicksNS());
        try {
            result["bundle"] = session.bundle(path);
        } catch (const std::exception& e) {
            result["bundleError"] = e.what();
        }
    }
    return result;
}

static Json once(Session& session, const Options& opts) {
    if (opts.warmup) {
        auto warm = perform(session, opts, {{"cmd", "run"}, {"frames", opts.warmup}});
        if (warm.at("state") != "frames") return warm;
    }
    bool measure = opts.command == "profile";
    if (measure) session.request({{"cmd", "profile"}, {"mode", opts.exact ? "exact" : "sample"}});
    auto result = perform(session, opts, opts.run);
    if (measure) result["profile"] = session.request({{"cmd", "report"}, {"top", opts.top}});
    if (!status(result)) {
        if (!opts.picture.empty())
            result["screenshot"] = session.request({{"cmd", "screenshot"},
                                                    {"path", utf8(opts.picture)},
                                                    {"screen", opts.action.value("screen", 0)}});
        auto& cmd = opts.command;
        if (cmd == "inspect" || cmd == "ps" || cmd == "devices" || cmd == "screenshot" || cmd == "dump")
            return session.request(opts.action);
    }
    return result;
}

static void interact(Session& session, const Options& opts) {
    std::cin.tie(nullptr);
    if (!opts.stdio) {
        std::cout << "D2 debugger. Type help for commands.\n";
        show(session.request({{"cmd", "status"}}));
    }
    constexpr size_t maxLine = 65536;
    std::string line;
    while (true) {
        if (!opts.stdio) std::cout << "peka> " << std::flush;
        line.clear();
        char ch;
        while (std::cin.get(ch) && ch != '\n') {
            if (line.size() <= maxLine) line += ch;
        }
        if (line.empty() && !std::cin) return;
        if (!opts.stdio && line.find_first_not_of(" \t\r") == std::string::npos) continue;
        Json reply, id;
        bool hasId = false, done = false;
        try {
            if (line.size() > maxLine) throw std::runtime_error("Request exceeds 65536 bytes");
            auto req = opts.stdio ? Json::parse(line) : command(line);
            if (!req.is_object() || !req.contains("cmd") || !req.at("cmd").is_string())
                throw std::runtime_error("Expected a JSON object with a command in cmd");
            if (req.contains("id")) {
                id = req.at("id");
                if (!id.is_primitive()) throw std::runtime_error("Expected a scalar request id");
                hasId = true;
                req.erase("id");
            }
            auto cmd = req.at("cmd").get<std::string>();
            done = cmd == "quit";
            if (cmd == "help")
                reply = response({{"help", commands}});
            else if (done)
                reply = response({{"state", "closed"}});
            else
                reply = response(perform(session, opts, req));
            if (!opts.stdio && !done) show(reply.at("result"));
        } catch (const std::exception& e) {
            reply = {{"ok", false}, {"error", e.what()}};
            if (!opts.stdio) std::cerr << e.what() << "\n";
        }
        if (opts.stdio) {
            if (hasId) reply["id"] = id;
            std::cout << encode(reply) << "\n" << std::flush;
        }
        if (done) return;
    }
}

static int shell(Session& session, const Options& opts) {
#ifdef _WIN32
    const bool tty = _isatty(0) && _isatty(1);
#else
    const bool tty = isatty(0) && isatty(1);
#endif
    const bool echo = tty && opts.lines.empty();
    auto output = perform(session, opts, {{"cmd", "wait"}, {"until", "terminal"}});
    std::string previous, line;
    size_t index = 0, serial = 0;
    while (true) {
        auto log = output.value("serial", "");
        if (log.size() > serial) std::cerr << printable(log.substr(serial));
        serial = log.size();
        if (status(output)) {
            std::cerr << "\n";
            show(output);
            return status(output);
        }
        auto current = output.value("console", "");
        std::string_view prefix = previous;
        while (!prefix.empty() && !current.starts_with(prefix)) {
            auto end = prefix.find('\n');
            prefix = end == std::string_view::npos ? std::string_view{} : prefix.substr(end + 1);
        }
        auto tail = current.substr(prefix.size());
        if (!previous.empty() && echo) {
            auto typed = tail.substr(0, tail.find('\n'));
            if (typed == line || typed == " " + line) tail.erase(0, typed.size() + 1);
        } else if (prefix.empty() && !previous.empty())
            std::cout << "\n";
        std::cout << printable(tail) << std::flush;
        if (output.at("state") == "halt" || !output.value("textMode", false)) break;
        if (!opts.lines.empty()) {
            if (index == opts.lines.size()) break;
            line = opts.lines[index++];
        } else {
            if (echo) std::cout << " " << std::flush;
            if (!std::getline(std::cin, line)) break;
            if (!line.empty() && line.back() == '\r') line.pop_back();
        }
        previous = std::move(current);
        output = perform(session, opts, {{"cmd", "exec"}, {"until", "terminal"}, {"text", line}});
    }
    std::cout << "\n";
    return 0;
}

static int execute(int argc, char** argv) {
    auto opts = parse(argc, argv);
    check(SDL_Init(0));
    std::signal(SIGINT, cancel);
    Session session(std::move(opts.launch));
    if (opts.command == "shell") return shell(session, opts);
    if (!opts.breakpoint.empty()) session.request({{"cmd", "break"}, {"where", opts.breakpoint}});
    if (opts.stdio || opts.command == "debug") {
        interact(session, opts);
        return 0;
    }
    auto result = once(session, opts);
    if (opts.json)
        std::cout << encode(response(result)) << "\n";
    else {
        if (result.contains("serial")) std::cout << printable(result.at("serial").get<std::string>());
        show(result);
        if (result.contains("bundleError")) std::cerr << result.at("bundleError").get<std::string>() << "\n";
    }
    return status(result);
}

int launch(int argc, char** argv) {
    if (argc < 2 || argv[1] == "--help"sv || argv[1] == "-h"sv) {
        std::cout << help;
        return 0;
    }
    if (argv[1] == "--version"sv) {
        std::cout << "Peka " PEKA_VERSION "\n";
        return 0;
    }
    int result = 2;
    try {
        if (!requested(argc, argv)) throw std::runtime_error("Unknown command. Use --help");
        result = execute(argc, argv);
    } catch (const std::exception& e) {
        bool json = false;
        for (int i = 1; i < argc; ++i)
            if (argv[i] == "--json"sv || argv[i] == "--stdio"sv) json = true;
        if (json)
            std::cout << encode({{"ok", false}, {"error", e.what()}}) << "\n";
        else
            std::cerr << "Peka: " << e.what() << "\n";
    }
    SDL_Quit();
    return result;
}
} // namespace dev
