#include "atlasdb/cli.hpp"

#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

using atlasdb::Command;
using atlasdb::Engine;
using atlasdb::Status;
using atlasdb::parse_command;

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
std::string session(Engine& db, const std::string& commands, bool interactive = false) {
    std::istringstream input(commands);
    std::ostringstream output;
    require(atlasdb::run_cli(db, input, output, interactive) == 0, "session exit");
    return output.str();
}
void grammar() {
    require(parse_command(" \t").command == Command::blank, "blank");
    require(parse_command("pInG").command == Command::ping, "case insensitive");
    require(parse_command(" STATS  ").command == Command::stats, "outer whitespace");
    require(parse_command("GET\tkey").arguments[0] == "key", "tab separator");
    const auto set = parse_command(R"(SET "key space" "a\"b\\c")");
    require(set.command == Command::set && set.arguments[0] == "key space" &&
            set.arguments[1] == R"(a"b\c)", "quoted escapes");
    require(parse_command(R"(SET key "")").arguments[1].empty(), "empty quoted value");
    require(parse_command("EXIT").command == Command::quit, "exit alias");
}
void malformed() {
    for (const auto* line : {"GET", "SET k", "SET k v extra", "PING x", "UNKNOWN", "\"GET\" key",
                             "GET a\"b", "GET a\\b", "GET \"abc", "GET \"a\"b", "GET \"a\\q\"",
                             "GET \"a\\", "GET a\r", "GET \"a\tb\"", "GET \x1b", "GET \xc3\xa9"}) {
        require(parse_command(line).command == Command::invalid, "malformed accepted");
    }
    const std::string nul{"GET a\0b", 7};
    require(parse_command(nul).command == Command::invalid, "NUL CLI rejected");
}
void commands() {
    Engine db;
    const auto out = session(db,
        "PING\nSET name Akshat\nGET name\nEXISTS name\nSET name \"two words\"\nGET name\n"
        "SET empty \"\"\nGET empty\nDELETE name\nGET name\nEXISTS name\nDELETE name\n"
        "GET \"\"\nSET missing\nSTATS\nQUIT\nPING\n");
    require(out == "PONG\nOK\nVALUE \"Akshat\"\n1\nOK\nVALUE \"two words\"\nOK\nVALUE \"\"\n"
                   "OK\nNOT_FOUND\n0\nNOT_FOUND\nINVALID_REQUEST\nINVALID_REQUEST\n"
                   "keys=1 payload_bytes=5 read_ops=7 write_ops=5\n", "full transcript");
}
void oversized() {
    Engine db;
    const std::string oversized_line(atlasdb::max_cli_line_bytes + 1, 'x');
    require(parse_command(oversized_line).command == Command::too_long, "parser cap");
    require(session(db, oversized_line + "\nPING\n") == "LIMIT_EXCEEDED\nPONG\n", "drain oversized line");
    require(session(db, oversized_line) == "LIMIT_EXCEEDED\n", "unterminated oversized line");
    const std::string value(1024 * 1024, 'v');
    require(session(db, "SET k " + value + "\nSET k " + value + "x\nSTATS\n") ==
            "OK\nLIMIT_EXCEEDED\nkeys=1 payload_bytes=1048577 read_ops=0 write_ops=2\n",
            "CLI engine boundary");
}
void binary_output() {
    Engine db;
    require(db.set("k", std::string{"\0\x1b\xff\"\\", 5}) == Status::ok, "seed binary");
    require(session(db, "GET k\n") == "VALUE \"\\x00\\x1B\\xFF\\\"\\\\\"\n", "safe escaped output");
}
void eof() {
    Engine db;
    require(session(db, "\r\nPING\r\nPING") == "PONG\nPONG\n", "CRLF and final line");
    require(session(db, "") == "", "batch EOF");
    require(session(db, "QUIT\n", true) ==
            "AtlasDB - in-memory session (data is lost on exit).\natlasdb> ", "interactive prompt");
    std::istringstream input("PING");
    input.setstate(std::ios::badbit);
    std::ostringstream output;
    require(atlasdb::run_cli(db, input, output, false) == 1, "input error");
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        const std::string_view name(argv[1]);
        if (name == "grammar") grammar();
        else if (name == "malformed") malformed();
        else if (name == "session") commands();
        else if (name == "oversized") oversized();
        else if (name == "binary_output") binary_output();
        else if (name == "eof") eof();
        else return 2;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
