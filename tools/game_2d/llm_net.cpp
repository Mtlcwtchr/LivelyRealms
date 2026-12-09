// LR-298: the network side of the talk's language model (see llm_net.hpp).
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <winhttp.h>
#else
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

#include "llm_net.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <thread>
#include <vector>

#include "net2d.hpp"

namespace llmnet {

namespace llm = lr::sim::llm;

std::string dechunk(const std::string& body) {
    // chunked: <hex>[;ext]\r\n<data>\r\n ... 0\r\n\r\n
    std::string out;
    size_t p = 0;
    for (;;) {
        const size_t eol = body.find("\r\n", p);
        if (eol == std::string::npos || eol == p) return body;
        size_t n = 0;
        try {
            size_t used = 0;
            n = std::stoul(body.substr(p, eol - p), &used, 16);
            const std::string rest = body.substr(p + used, eol - p - used);
            if (!rest.empty() && rest[0] != ';' && rest[0] != ' ') return body;
        } catch (...) {
            return body;
        }
        p = eol + 2;
        if (n == 0) return out;
        if (p + n > body.size()) return body;
        out.append(body, p, n);
        p += n;
        if (body.compare(p, 2, "\r\n") != 0) return body;
        p += 2;
    }
}

#ifdef _WIN32
namespace {
std::wstring wide(const std::string& u) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, u.c_str(), -1, nullptr, 0);
    std::wstring w(size_t(std::max(n, 1)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, u.c_str(), -1, w.data(), n);
    w.resize(size_t(std::max(n - 1, 0)));
    return w;
}

llm::HttpResponse winhttpSend(const llm::Url& u, const llm::HttpRequest& r, int timeoutMs) {
    llm::HttpResponse out;
    HINTERNET ses = WinHttpOpen(L"LivelyRealms/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return out.error = "winhttp_open", out;
    WinHttpSetTimeouts(ses, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    HINTERNET con = WinHttpConnect(ses, wide(u.host).c_str(), INTERNET_PORT(u.port), 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, wide(r.method).c_str(), wide(u.path).c_str(), nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES, u.scheme == "https" ? WINHTTP_FLAG_SECURE : 0)
                        : nullptr;
    auto close = [&] {
        if (req) WinHttpCloseHandle(req);
        if (con) WinHttpCloseHandle(con);
        WinHttpCloseHandle(ses);
    };
    if (!req) return close(), out.error = "winhttp_connect", out;
    std::wstring hdr;
    for (const auto& [k, v] : r.headers) hdr += wide(k) + L": " + wide(v) + L"\r\n";
    const BOOL sent = WinHttpSendRequest(req, hdr.c_str(), DWORD(-1L), LPVOID(r.body.data()), DWORD(r.body.size()),
                                         DWORD(r.body.size()), 0);
    if (!sent || !WinHttpReceiveResponse(req, nullptr)) {
        out.error = "winhttp_send " + std::to_string(GetLastError());
        return close(), out;
    }
    DWORD status = 0, len = sizeof status;
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len,
                        WINHTTP_NO_HEADER_INDEX);
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) break;
        std::string chunk(avail, '\0');
        DWORD got = 0;
        if (!WinHttpReadData(req, chunk.data(), avail, &got) || got == 0) break;
        out.body.append(chunk.data(), got);
    }
    out.code = int(status);
    close();
    return out;
}
} // namespace
#endif

llm::HttpResponse send(const llm::HttpRequest& r, int timeoutMs) {
    llm::HttpResponse out;
    llm::Url u;
    if (!llm::splitUrl(r.url, u)) return out.error = "bad_url", out;
    if (u.scheme == "https") {
#ifdef _WIN32
        return winhttpSend(u, r, timeoutMs);
#else
        return out.error = "https_unsupported", out;
#endif
    }
    int code = 0;
    std::string err;
    net2d::Addr a{u.host, u.port};
    out.body = dechunk(net2d::httpCall(a, r.method, u.path, r.body, r.headers, &code, timeoutMs, &err));
    out.code = code;
    out.error = err;
    return out;
}

// --- the worker --------------------------------------------------------------------------------

namespace {
std::atomic<bool> g_run{false};
std::thread g_thread;
std::mutex g_mu;
} // namespace

void start(llm::Broker& b) {
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_run) return;
    g_run = true;
    g_thread = std::thread([&b] {
        while (g_run) {
            llm::Job j;
            if (b.next(j)) b.finish(j, send(j.req, j.cfg.timeoutMs));
            else std::this_thread::sleep_for(std::chrono::milliseconds(40));
        }
    });
}

void stop() {
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_run) return;
    g_run = false;
    if (g_thread.joinable()) g_thread.join();
}

// --- the bundled server -------------------------------------------------------------------------

namespace {
#ifdef _WIN32
PROCESS_INFORMATION g_server{};
#else
pid_t g_server = 0;
#endif
std::mutex g_serverMu;

bool answers(const std::string& baseUrl) {
    llm::Url u;
    if (!llm::splitUrl(baseUrl, u) || u.scheme != "http") return false;
    int code = 0;
    net2d::httpCall(net2d::Addr{u.host, u.port}, "GET", "/health", "", {}, &code, 600);
    return code == 200 || code == 503;   // 503: up, still loading the model
}
} // namespace

std::string ensureLocalServer(const lr::sim::Json& spec, const std::string& root, const std::string& baseUrl) {
    std::lock_guard<std::mutex> lock(g_serverMu);
    if (answers(baseUrl)) return {};
#ifdef _WIN32
    if (g_server.hProcess && WaitForSingleObject(g_server.hProcess, 0) == WAIT_TIMEOUT) return {};   // still starting
#else
    if (g_server > 0 && waitpid(g_server, nullptr, WNOHANG) == 0) return {};
#endif
    namespace fs = std::filesystem;
    fs::path exe = fs::path(root) / spec.value("exe", std::string("llm/llama-server"));
#ifdef _WIN32
    if (exe.extension().empty()) exe += ".exe";
#endif
    const fs::path model = fs::path(root) / spec.value("model_file", std::string());
    if (!fs::exists(exe)) return "no_exe";
    if (!fs::is_regular_file(model)) return "no_model_file";
    std::vector<std::string> args = {exe.string(), "-m", model.string()};
    for (const auto& a : spec.value("args", lr::sim::Json::array()))
        if (a.is_string()) args.push_back(a.get<std::string>());
#ifdef _WIN32
    std::wstring cmd;
    for (const auto& a : args) cmd += L"\"" + wide(a) + L"\" ";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    g_server = PROCESS_INFORMATION{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &g_server))
        return "spawn_failed";
    CloseHandle(g_server.hThread);
    g_server.hThread = nullptr;
#else
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    if (posix_spawn(&g_server, argv[0], nullptr, nullptr, argv.data(), environ) != 0) {
        g_server = 0;
        return "spawn_failed";
    }
#endif
    return {};
}

void stopLocalServer() {
    std::lock_guard<std::mutex> lock(g_serverMu);
#ifdef _WIN32
    if (g_server.hProcess) {
        TerminateProcess(g_server.hProcess, 0);
        CloseHandle(g_server.hProcess);
        g_server = PROCESS_INFORMATION{};
    }
#else
    if (g_server > 0) {
        kill(g_server, SIGTERM);
        waitpid(g_server, nullptr, 0);
        g_server = 0;
    }
#endif
}

} // namespace llmnet
