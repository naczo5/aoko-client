// tests/transport_tests.cpp
// Pure transport helper checks: action acknowledgement state, JSON escaping and
// field writing, inbound framing/tracker integration, reply drain ordering and
// capability line framing over a loopback socket pair.
#include <winsock2.h>
#include <windows.h>

#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

#include "transport/action_ack.h"
#include "transport/connection.h"
#include "transport/socket_server.h"
#include "transport/state_json.h"

static int g_failures = 0;
static std::vector<std::string> g_logs;

static void LogSink(const std::string& message)
{
    g_logs.push_back(message);
}

static void ExpectTrue(bool condition, const char* message)
{
    if (!condition) {
        std::cerr << "FAIL: " << message << std::endl;
        ++g_failures;
    }
}

static void ExpectEq(const std::string& expected, const std::string& actual,
                     const char* message)
{
    if (expected != actual) {
        std::cerr << "FAIL: " << message << " expected='" << expected
                  << "' actual='" << actual << "'" << std::endl;
        ++g_failures;
    }
}

static void TestLastActionState()
{
    lc::transport::LastActionState state;
    ExpectEq("\"lastActionId\":0,\"lastActionResult\":\"\"",
             state.LastActionJson(), "initial action json");

    state.Set(0, "queued");
    state.Set(-3, "queued");
    ExpectEq("\"lastActionId\":0,\"lastActionResult\":\"\"",
             state.LastActionJson(), "non-positive request ids ignored");

    state.Set(5, "queued");
    state.Set(4, "rejected");
    ExpectEq("\"lastActionId\":5,\"lastActionResult\":\"queued\"",
             state.LastActionJson(), "older ack ignored");
    state.Set(5, "rejected");
    ExpectEq("\"lastActionId\":5,\"lastActionResult\":\"rejected\"",
             state.LastActionJson(), "equal ack replaces result");
    state.Reset();
    ExpectEq("\"lastActionId\":0,\"lastActionResult\":\"\"",
             state.LastActionJson(), "reset action json");
}

static void TestJsonHelpers()
{
    const std::string raw = std::string("a\"b\\c\nd\re\tf") + char(1) + char(0x1f) + char(0x7f);
    const std::string expected = std::string("a\\\"b\\\\c\\nd\\re\\tf\\u0001\\u001f") + char(0x7f);
    ExpectEq(expected, lc::transport::JsonEscape(raw), "json escape controls");

    lc::transport::JsonObjectWriter writer;
    writer.Raw("type", "\"state\"");
    writer.Bool("partial", true);
    writer.String("name", "a\nb\"c");
    writer.Int("n", -7);
    writer.UInt64("ms", 1234567890123ULL);
    writer.Raw("health", "20.0");
    writer.RawMembers("\"lastActionId\":3,\"lastActionResult\":\"queued\"");
    ExpectEq("{\"type\":\"state\",\"partial\":true,\"name\":\"a\\nb\\\"c\","
             "\"n\":-7,\"ms\":1234567890123,\"health\":20.0,"
             "\"lastActionId\":3,\"lastActionResult\":\"queued\"}\n",
             writer.FinishLine(), "json object writer");
}

static void CollectLine(const std::string& line, void* context)
{
    static_cast<std::vector<std::string>*>(context)->push_back(line);
}

static void TestConnectionFraming()
{
    lc::transport::ConnectionFramer framer(2048);
    std::vector<std::string> lines;
    g_logs.clear();
    framer.ObserveChunk("{\"a\":", 5, CollectLine, &lines, LogSink);
    ExpectTrue(lines.empty(), "partial line pending");
    const std::string rest = "1}\r\n{\"b\":2}\n";
    framer.ObserveChunk(rest.data(), rest.size(), CollectLine, &lines, LogSink);
    ExpectTrue(lines.size() == 2, "two framed lines");
    if (lines.size() == 2) {
        ExpectEq("{\"a\":1}", lines[0], "CRLF strip");
        ExpectEq("{\"b\":2}", lines[1], "LF strip");
    }
    ExpectTrue(g_logs.empty(), "no framing logs for valid lines");

    g_logs.clear();
    lines.clear();
    AccountCommandRouter::ClearReplies();
    std::string command =
        "{\"type\":\"accountCommand\",\"action\":\"setSession\",\"requestId\":77,\"token\":\"";
    command.append(AccountCommandRouter::kCommandLineLimit + 16, 'A');
    command += "\"}\n";
    for (std::size_t offset = 0; offset < command.size(); offset += 4096) {
        const std::size_t take = (std::min)(std::size_t(4096), command.size() - offset);
        framer.ObserveChunk(command.data() + offset, take, CollectLine, &lines, LogSink);
    }
    ExpectTrue(g_logs.size() == 1 && g_logs[0].find("Rejected account/server command line over 65536 bytes.") != std::string::npos,
               "oversize command logged once");
    std::string reply;
    ExpectTrue(AccountCommandRouter::PeekReply(&reply), "oversize reply queued");
    ExpectTrue(reply.find("\"requestId\":77") != std::string::npos, "oversize reply request id");
    ExpectTrue(reply.find("\"action\":\"setSession\"") != std::string::npos, "oversize reply action");
    ExpectTrue(reply.find("\"error\":\"line_too_long\"") != std::string::npos, "oversize reply error");
    ExpectTrue(reply.find("AAAA") == std::string::npos, "oversize reply omits token");
    AccountCommandRouter::ClearReplies();

    // A normal command earlier in the same recv chunk must have its reply
    // queued before a later over-long command's tracker rejection.
    AccountCommandRouter::ClearReplies();
    lc::transport::ConnectionFramer ordered(4096);
    const std::string normal =
        "{\"type\":\"accountCommand\",\"action\":\"getSession\",\"requestId\":5}\n";
    const std::string mixed = normal + command;
    auto onOrderedLine = [](const std::string& line, void*) {
        if (line.size() <= AccountCommandRouter::kCommandLineLimit &&
            line.find("\"requestId\":5") != std::string::npos) {
            AccountCommandRouter::PushReply("normal-5\n");
        }
    };
    ordered.ObserveChunk(mixed.data(), mixed.size(), onOrderedLine, nullptr, LogSink);
    ExpectTrue(AccountCommandRouter::PeekReply(&reply) && reply == "normal-5\n",
               "normal command reply precedes later oversize reply");
    AccountCommandRouter::PopReply();
    ExpectTrue(AccountCommandRouter::PeekReply(&reply) &&
               reply.find("\"requestId\":77") != std::string::npos,
               "oversize reply follows normal reply");
    AccountCommandRouter::ClearReplies();
}

static int g_replySendMode = 1;
static std::vector<std::string> g_sentReplies;

static int FakeSendReply(SOCKET, const std::string& line)
{
    if (g_replySendMode < 0) return -1;
    if (g_replySendMode == 0) return 0;
    g_sentReplies.push_back(line);
    return 1;
}

static void TestReplyDrain()
{
    AccountCommandRouter::ClearReplies();
    g_sentReplies.clear();
    g_replySendMode = 0;
    AccountCommandRouter::PushReply("one\n");
    AccountCommandRouter::PushReply("two\n");
    lc::transport::DrainCommandReplies(FakeSendReply, INVALID_SOCKET);
    ExpectTrue(g_sentReplies.empty(), "backpressure sends nothing");
    std::string front;
    ExpectTrue(AccountCommandRouter::PeekReply(&front) && front == "one\n",
               "backpressure keeps front reply");
    g_replySendMode = 1;
    lc::transport::DrainCommandReplies(FakeSendReply, INVALID_SOCKET);
    ExpectTrue(g_sentReplies.size() == 2 && g_sentReplies[0] == "one\n" &&
               g_sentReplies[1] == "two\n", "replies sent in FIFO order");
    ExpectTrue(!AccountCommandRouter::PeekReply(&front), "queue empty after drain");

    g_replySendMode = -1;
    AccountCommandRouter::PushReply("three\n");
    lc::transport::DrainCommandReplies(FakeSendReply, INVALID_SOCKET);
    ExpectTrue(!AccountCommandRouter::PeekReply(&front), "terminal failure clears backlog");
    AccountCommandRouter::ClearReplies();
}

static bool MakeLoopbackPair(SOCKET* clientOut, SOCKET* serverOut)
{
    SOCKET listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener == INVALID_SOCKET) return false;
    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(listener, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR ||
        listen(listener, 1) == SOCKET_ERROR) {
        closesocket(listener);
        return false;
    }
    int length = sizeof(addr);
    if (getsockname(listener, (sockaddr*)&addr, &length) == SOCKET_ERROR) {
        closesocket(listener);
        return false;
    }
    SOCKET client = socket(AF_INET, SOCK_STREAM, 0);
    if (client == INVALID_SOCKET ||
        connect(client, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        if (client != INVALID_SOCKET) closesocket(client);
        closesocket(listener);
        return false;
    }
    SOCKET server = accept(listener, nullptr, nullptr);
    closesocket(listener);
    if (server == INVALID_SOCKET) {
        closesocket(client);
        return false;
    }
    *clientOut = client;
    *serverOut = server;
    return true;
}

static void TestCapabilityFraming()
{
    SOCKET client = INVALID_SOCKET;
    SOCKET server = INVALID_SOCKET;
    if (!MakeLoopbackPair(&client, &server)) {
        ExpectTrue(false, "loopback pair for capabilities");
        return;
    }
    g_logs.clear();
    lc::transport::CapabilitySender sender;
    const std::string line = "{\"type\":\"capabilities\",\"modules\":[]}\n";
    ExpectTrue(sender.TrySend(server, line.c_str(), true, LogSink) == 1,
               "capabilities line sent");
    ExpectTrue(sender.TrySend(server, line.c_str(), false, LogSink) == 1,
               "capabilities line sent again");
    ExpectTrue(sender.TrySend(INVALID_SOCKET, line.c_str(), true, LogSink) == -1,
               "invalid socket rejected");

    DWORD timeoutMs = 2000;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeoutMs, sizeof(timeoutMs));
    std::string received(line.size() * 2, '\0');
    std::size_t total = 0;
    while (total < received.size()) {
        const int got = recv(client, &received[total],
                             (int)(received.size() - total), 0);
        if (got <= 0) break;
        total += static_cast<std::size_t>(got);
    }
    received.resize(total);
    ExpectEq(line + line, received, "capabilities frames stay contiguous");
    ExpectTrue(g_logs.empty(), "capabilities send logs nothing on success");
    closesocket(client);
    closesocket(server);
}

int main()
{
    WSADATA wsaData;
    WSAStartup(MAKEWORD(2, 2), &wsaData);

    TestLastActionState();
    TestJsonHelpers();
    TestConnectionFraming();
    TestReplyDrain();
    TestCapabilityFraming();

    WSACleanup();
    if (g_failures != 0) {
        std::cerr << "transport_tests failed: " << g_failures << std::endl;
        return 1;
    }
    std::cout << "transport_tests: all passed" << std::endl;
    return 0;
}
