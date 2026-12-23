#include "dol.hpp"

#include <netkit/body/async_buffer_body.hpp>

#include "dol_builder.hpp"

#include <nlohmann/json.hpp>

#include <netkit/http/async_server.hpp>
#include <netkit/body/async_file_body.hpp>

netkit::io::task<netkit::http::server::async_response>
get_dol_builder_index(const netkit::http::server::async_request& req) {
    netkit::http::server::async_response resp;

    resp.http_status = 200;
    resp.content_type = "text/html";
    resp.body = netkit::body::make_body<netkit::body::async_file_body>(std::filesystem::path("dol-builder.html"));

    co_return resp;
}

netkit::io::task<netkit::http::server::async_response>
get_handle_dol(const netkit::http::server::async_request& req, std::optional<std::size_t> len) {
    netkit::http::server::async_response resp;

    auto json_error = [&](const std::string& error, int status) {
        nlohmann::json ret;
        ret["success"] = false;
        ret["error"] = error;

        resp.http_status = status;
        resp.content_type = "application/json";
        resp.body = netkit::body::make_body<
            netkit::body::async_buffer_body
        >(ret.dump());
    };

    if (req.method != "POST") {
        json_error("Invalid method", 405);
        co_return resp;
    }

    if (req.content_type != "application/json") {
        json_error("Invalid content type", 400);
        co_return resp;
    }

    nlohmann::json in;

    try {
        auto data = co_await req.body->read_all(len);
        in = nlohmann::json::parse(data);
    } catch (const std::exception& e) {
        std::cerr << "create_dol: " << e.what() << "\n";
        json_error("Invalid JSON", 400);
        co_return resp;
    }

    if (!in.contains("path") || !in.at("path").is_string()) {
        json_error("Missing or invalid target path", 400);
        co_return resp;
    }

    const std::string target_path = in["path"].get<std::string>();

    if (target_path.empty() || target_path.size() > 1024) {
        json_error("Invalid target path", 400);
        co_return resp;
    }

    std::optional<std::array<uint8_t, bytes>> dol_data;

    try {
        dol_data = create_patched_dol(target_path);
    } catch (const std::exception& e) {
        std::cerr << "Forwarder generation failed: "
                  << e.what() << "\n";

        json_error("Failed to generate forwarder", 500);
        co_return resp;
    }

    if (!dol_data.has_value() || dol_data->empty()) {
        json_error("Failed to generate forwarder", 500);
        co_return resp;
    }

    std::string binary_data(
        reinterpret_cast<const char*>(dol_data->data()),
        dol_data->size()
    );

    resp.http_status = 200;
    resp.content_type = "application/octet-stream";
    resp.body = netkit::body::make_body<netkit::body::async_buffer_body>(std::move(binary_data));

    co_return resp;
}