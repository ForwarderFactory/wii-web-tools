#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>

#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include <unistd.h>

#include <netkit/http/async_server.hpp>
#include <netkit/body/async_file_body.hpp>
#include <netkit/body/async_buffer_body.hpp>

#include <nlohmann/json.hpp>

#include "banner_renderer.hpp"
#include "dol.hpp"

constexpr int PORT = 8080;
constexpr std::size_t MAX_REQUEST_SIZE = 128000000;

static netkit::io::task<netkit::http::server::async_response>
get_index(const netkit::http::server::async_request& req) {
    netkit::http::server::async_response resp;

    resp.content_type = "text/html";
    resp.body = netkit::body::make_body<netkit::body::async_file_body>(std::filesystem::path("index.html"));

    co_return resp;
}

static netkit::http::server::async_response make_text_response(int status, std::string_view body) {
    netkit::http::server::async_response resp;

    resp.http_status = status;
    resp.content_type = "text/plain";
    resp.body = netkit::body::make_body<netkit::body::async_buffer_body>(std::string(body));
    return resp;
}

static netkit::io::task<netkit::http::server::async_response>
get_banner_renderer_style(const netkit::http::server::async_request& req) {
    netkit::http::server::async_response resp;

    resp.content_type = "text/css";
    resp.body = netkit::body::make_body<netkit::body::async_file_body>(std::filesystem::path("index.css"));

    co_return resp;
}

static netkit::io::task<netkit::http::server::async_response>
handle_request(const netkit::http::server::async_request& req) {
    std::cout << "Received request from: " << req.ip_address << "\n"
              << "Endpoint: " << req.endpoint << "\n"
              << "Method: " << req.method << "\n"
              << "User-Agent: " << req.user_agent << "\n";

    for (const auto& [name, value] : req.headers) {
        std::cout << name << ": " << value << "\n";
    }

    std::string endpoint = req.endpoint;
    if (!endpoint.empty() && endpoint.back() == '/') {
        endpoint.pop_back();
    }

    std::size_t len = 0;
    if (req.headers.contains("content-length")) {
        const auto& value = req.headers.at("content-length");
        auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), len);

        if (ec != std::errc{} || ptr != value.data() + value.size()) {
            co_return make_text_response(400, "400: Invalid Content-Length header");
        }
        if (len > MAX_REQUEST_SIZE) {
            co_return make_text_response(413, "413: Payload too large");
        }
    }

    if (endpoint.empty()) {
        co_return co_await get_index(req);
    }
    if (endpoint == "/banner-renderer") {
        co_return co_await get_banner_renderer_index(req);
    }
    if (endpoint == "/dol-builder") {
        co_return co_await get_dol_builder_index(req);
    }
    if (endpoint == "/index.css") {
        co_return co_await get_banner_renderer_style(req);
    }
    if (endpoint == "/api/render-banner") {
        co_return co_await get_render_banner(req);
    }
    if (endpoint == "/api/check_banner_status") {
        if (!len && req.headers.contains("Connection") && req.headers.at("Connection") != "close") {
            co_return make_text_response(400, "400: Invalid Content-Length header");
        }
        co_return co_await check_banner_status(req, len);
    }
    if (endpoint == "/api/create_dol") {
        if (!len && req.headers.contains("Connection") && req.headers.at("Connection") != "close") {
            co_return make_text_response(400, "400: Invalid Content-Length header");
        }

        co_return co_await get_handle_dol(req, len);
    }
    if (endpoint == "/api/recent") {
        co_return co_await get_recent_renders(req);
    }
    if (endpoint.starts_with("/get")) {
        co_return co_await get_banner_index(req);
    }

    co_return make_text_response(404, "404: Not found here. Oops.\n");
}

static netkit::io::task<> run_server(netkit::io::io_context& ctx) {
    netkit::http::server::async_server server(
        ctx,
        netkit::http::server::server_settings{
            .port = PORT,
            .enable_session = false,
            .trust_x_forwarded_for = true,
        },
        [&](const netkit::http::server::async_request& req)
            -> netkit::io::task<netkit::http::server::async_response> {
            co_return co_await handle_request(req);
        });

    co_await server.run();
    co_return;
}

int main(int argc, char** argv) {
    std::filesystem::create_directories(TEMP_DIRECTORY);

    load_renders_index();
    std::thread(cleanup_old_renders).detach();

    netkit::io::io_context ctx;

    std::cout << "Server started on port " << PORT << std::endl;

    ctx.spawn(run_server(ctx));
    ctx.run();

    return EXIT_SUCCESS;
}
