#pragma once
// LR-298: the network side of the talk's language model (sim/llm_dialogue.hpp): the transport
// (plain HTTP through net2d for the bundled local server; HTTPS through WinHTTP on Windows for
// a third-party API), the worker thread that runs the broker's jobs, and the bundled
// llama-server started on demand.
#include <string>

#include "sim/llm_dialogue.hpp"

namespace llmnet {

// One request: http:// by sockets, https:// by the system's TLS (WinHTTP; elsewhere code 0,
// error "https_unsupported").
lr::sim::llm::HttpResponse send(const lr::sim::llm::HttpRequest& r, int timeoutMs);

// A chunked HTTP body put together ("" stays ""); a body that is not chunked comes back as is.
std::string dechunk(const std::string& body);

// The worker: a thread that takes the broker's jobs until stop(). Safe to call start() twice.
void start(lr::sim::llm::Broker& b);
void stop();

// The bundled server (content/ai/llm_dialogue.json providers.local.server): started once when
// the local provider is on and nothing answers at its URL. `root` is the game's folder (the
// exe and the model file are relative to it). "" when running or started, else why not
// (no_exe, no_model_file, spawn_failed).
std::string ensureLocalServer(const lr::sim::Json& serverSpec, const std::string& root, const std::string& baseUrl);
void stopLocalServer();

} // namespace llmnet
