#include <string>
#include <filesystem>
#include <atomic>
#include <unordered_map>
#include <mutex>
#include <fstream>
#include <iostream>
#include <thread>

#include <nlohmann/json.hpp>

#include <netkit/http/async_server.hpp>
#include <netkit/body/async_file_body.hpp>
#include <netkit/body/async_buffer_body.hpp>
#include <netkit/http/async_multipart_reader.hpp>

#include "sha256.hpp"
#include "banner_renderer.hpp"

#ifndef _WIN32
#include <spawn.h>
#include <sys/wait.h>
#else
#include <windows.h>
#endif

#ifdef _WIN32
bool run_wbr(const std::filesystem::path& output_file,
             const std::filesystem::path& output_video,
             bool add_icon) {
    std::wstring command = L"wbr";

    command += L" \"" + output_file.wstring() + L"\"";
    command += L" -o \"" + output_video.wstring() + L"\"";

    if (add_icon) {
        command += L" --icon";
    }

    STARTUPINFOW startup_info{};
    startup_info.cb = sizeof(startup_info);

    PROCESS_INFORMATION process_info{};

    if (!CreateProcessW(
            nullptr,
            command.data(),
            nullptr,
            nullptr,
            FALSE,
            0,
            nullptr,
            nullptr,
            &startup_info,
            &process_info)) {
        return false;
            }

    WaitForSingleObject(process_info.hProcess, INFINITE);

    DWORD exit_code = 1;
    const bool success =
        GetExitCodeProcess(process_info.hProcess, &exit_code) &&
        exit_code == 0;

    CloseHandle(process_info.hThread);
    CloseHandle(process_info.hProcess);

    return success;
}
#else
extern char** environ;

bool run_wbr(const std::filesystem::path& output_file,
             const std::filesystem::path& output_video,
             bool add_icon) {
    std::vector<std::string> arguments = {
        "wbr",
        output_file.string(),
        "-o",
        output_video.string(),
    };

    if (add_icon) {
        arguments.emplace_back("--icon");
    }

    std::vector<char*> argv;
    argv.reserve(arguments.size() + 1);
    for (auto& argument : arguments) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);

    pid_t pid = -1;
    if (::posix_spawnp(&pid, "wbr", nullptr, nullptr, argv.data(), environ) != 0) {
        return false;
    }

    int status = 0;
    if (::waitpid(pid, &status, 0) == -1) {
        return false;
    }

    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}
#endif

enum class status {
    processing,
    finished
};

struct banner_tracker {
    std::string key{};
    std::atomic<status> render_status;
    std::string actual_filename{};
    std::string original_filename{};
    std::string content_hash{};
    bool icon{false};
    bool hidden{false};
    std::int64_t uploaded_at{0};

    banner_tracker& operator=(const banner_tracker& other) {
        key = other.key;
        actual_filename = other.actual_filename;
        original_filename = other.original_filename;
        content_hash = other.content_hash;
        icon = other.icon;
        hidden = other.hidden;
        uploaded_at = other.uploaded_at;
        render_status.store(other.render_status.load());
        return *this;
    }
};

std::unordered_map<std::string, banner_tracker> banner_trackers;
std::mutex banner_trackers_mutex;

std::int64_t now_unix_seconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();
}

void save_renders_index_locked() {
    nlohmann::json out = nlohmann::json::object();

    for (const auto& [key, tracker] : banner_trackers) {
        out[key] = {
            {"actual_filename", tracker.actual_filename},
            {"original_filename", tracker.original_filename},
            {"content_hash", tracker.content_hash},
            {"icon", tracker.icon},
            {"hidden", tracker.hidden},
            {"uploaded_at", tracker.uploaded_at},
            {"finished", tracker.render_status.load() == status::finished},
        };
    }

    std::ofstream of{RENDERS_INDEX_FILE, std::ofstream::trunc};
    of << out.dump();
}

void load_renders_index() {
    if (!std::filesystem::is_regular_file(RENDERS_INDEX_FILE)) {
        return;
    }

    nlohmann::json in;
    try {
        std::ifstream ifs{RENDERS_INDEX_FILE};
        in = nlohmann::json::parse(ifs);
    } catch (std::exception& e) {
        std::cerr << "Failed to load renders index: " << e.what() << "\n";
        return;
    }

    std::lock_guard<std::mutex> lock(banner_trackers_mutex);

    for (auto it = in.begin(); it != in.end(); ++it) {
        const std::string& key = it.key();
        const auto& v = it.value();

        std::string actual_filename = v.value("actual_filename", "");
        bool finished = v.value("finished", false);

        if (!finished || !std::filesystem::is_regular_file(actual_filename)) {
            continue;
        }

        banner_tracker tracker;
        tracker.key = key;
        tracker.actual_filename = actual_filename;
        tracker.original_filename = v.value("original_filename", "");
        tracker.content_hash = v.value("content_hash", "");
        tracker.icon = v.value("icon", false);
        tracker.hidden = v.value("hidden", false);
        tracker.uploaded_at = v.value("uploaded_at", static_cast<std::int64_t>(0));
        tracker.render_status = status::finished;

        banner_trackers[key] = tracker;
    }

    std::cout << "Loaded " << banner_trackers.size() << " render(s) from index\n";
}

[[noreturn]] void cleanup_old_renders() {
    while (true) {
        std::this_thread::sleep_for(CLEANUP_INTERVAL);

        auto cutoff = now_unix_seconds() - std::chrono::duration_cast<std::chrono::seconds>(RENDER_TTL).count();
        std::vector<std::string> expired_keys;

        {
            std::lock_guard<std::mutex> lock(banner_trackers_mutex);

            for (const auto& [key, tracker] : banner_trackers) {
                if (tracker.uploaded_at != 0 && tracker.uploaded_at < cutoff) {
                    expired_keys.push_back(key);
                }
            }

            for (const auto& key : expired_keys) {
                banner_trackers.erase(key);
            }

            if (!expired_keys.empty()) {
                save_renders_index_locked();
            }
        }

        for (const auto& key : expired_keys) {
            std::error_code ec;
            std::filesystem::remove_all(std::filesystem::path(TEMP_DIRECTORY) / key, ec);
            if (ec) {
                std::cerr << "Failed to remove expired render " << key << ": " << ec.message() << "\n";
            }
        }

        if (!expired_keys.empty()) {
            std::cout << "Cleanup: removed " << expired_keys.size() << " render(s) older than 2 weeks\n";
        }
    }
}

netkit::io::task<netkit::http::server::async_response>
get_banner_renderer_index(const netkit::http::server::async_request& req) {
    netkit::http::server::async_response resp;

    resp.http_status = 200;
    resp.content_type = "text/html";
    resp.body = netkit::body::make_body<netkit::body::async_file_body>(std::filesystem::path("banner-renderer.html"));

    co_return resp;
}

std::string sanitize_filename(const std::string& input) {
    std::string result;
    result.reserve(input.size());

    const std::string invalid_chars = R"(<>:"/\|?*)";

    for (char c : input) {
        if (static_cast<unsigned char>(c) < 32) {
            continue;
        }

        if (invalid_chars.find(c) != std::string::npos) {
            result += '_';
        } else {
            result += c;
        }
    }

    while (!result.empty() && (result.back() == ' ' || result.back() == '.')) {
        result.pop_back();
    }

    while (!result.empty() && result.front() == ' ') {
        result.erase(result.begin());
    }

    if (result.empty()) {
        result = "file";
    }

    static const std::unordered_set<std::string> reserved = {
        "CON","PRN","AUX","NUL",
        "COM1","COM2","COM3","COM4","COM5","COM6","COM7","COM8","COM9",
        "LPT1","LPT2","LPT3","LPT4","LPT5","LPT6","LPT7","LPT8","LPT9"
    };

    std::string upper = result;
    std::ranges::transform(upper, upper.begin(), [](unsigned char c) {
        return std::toupper(c);
    });

    if (reserved.contains(upper)) {
        result = "_" + result;
    }

    constexpr size_t max_length = 255;
    if (result.size() > max_length) {
        result = result.substr(0, max_length);
    }

    return result;
}

netkit::io::task<std::optional<std::string>>
save_and_start_render(netkit::http::utility::async_multipart_part& part, bool add_icon, bool hidden) {
    const std::string key = netkit::utility::generate_random_string(32);

    std::filesystem::path wd = TEMP_DIRECTORY / key;
    std::filesystem::path sanitized_name = sanitize_filename(part.filename);
    std::filesystem::path output_file = wd.string() / sanitized_name;

    if (!std::filesystem::is_directory(wd)) {
        std::filesystem::create_directories(wd);
    }

    streaming_hasher hasher;

    {
        std::ofstream of{output_file, std::ofstream::binary};

        char buffer[8192];
        while (true) {
            auto result = co_await part.data->read(buffer, sizeof(buffer));

            if (result.get_bytes_read() > 0) {
                of.write(buffer, static_cast<long>(result.get_bytes_read()));
                hasher.update(buffer, result.get_bytes_read());
            }

            if (result.get_status() == netkit::body::read_status::eof) {
                break;
            }

            if (result.get_status() == netkit::body::read_status::error) {
                throw std::runtime_error{"encountered an error"};
            }
        }
    }

    if (!std::filesystem::exists(output_file)) {
        co_return std::nullopt;
    }

    std::string content_hash = hasher.hex_digest();

    {
        std::lock_guard<std::mutex> lock(banner_trackers_mutex);

        for (auto &tracker: banner_trackers | std::views::values) {
            if (tracker.render_status.load() != status::finished) continue;
            if (tracker.content_hash != content_hash) continue;
            if (tracker.icon != add_icon) continue;
            if (!std::filesystem::is_regular_file(tracker.actual_filename)) continue;

            std::error_code ec;
            std::filesystem::remove_all(wd, ec);

            banner_tracker cache_hit;
            cache_hit.key = key;
            cache_hit.actual_filename = tracker.actual_filename;
            cache_hit.original_filename = sanitized_name.string();
            cache_hit.content_hash = content_hash;
            cache_hit.icon = add_icon;
            cache_hit.hidden = hidden;
            cache_hit.uploaded_at = now_unix_seconds();
            cache_hit.render_status = status::finished;

            banner_trackers[key] = cache_hit;
            save_renders_index_locked();

            co_return key;
        }
    }

    std::string output_video = output_file.string();
    auto ext = output_video.find_last_of('.');
    if (ext != std::string::npos) {
        output_video = output_video.substr(0, ext);
    }
    output_video += ".mp4";

    {
        std::lock_guard<std::mutex> lock(banner_trackers_mutex);

        auto [it, inserted] = banner_trackers.try_emplace(key);
        auto& _tracker = it->second;

        _tracker.key = key;
        _tracker.actual_filename = output_video;
        _tracker.original_filename = sanitized_name.string();
        _tracker.content_hash = content_hash;
        _tracker.icon = add_icon;
        _tracker.hidden = hidden;
        _tracker.uploaded_at = now_unix_seconds();
        _tracker.render_status = status::processing;

        save_renders_index_locked();
    }

    std::thread([output_file, output_video, key, add_icon]() {
        run_wbr(output_file, output_video, add_icon);

        {
            std::lock_guard<std::mutex> lock(banner_trackers_mutex);

            auto it = banner_trackers.find(key);
            if (it != banner_trackers.end()) {
                it->second.render_status = status::finished;
                save_renders_index_locked();
            }
        }
    }).detach();

    co_return key;
}

netkit::io::task<std::vector<std::string>>
render_banners(const netkit::http::server::async_request& req) {
    std::string boundary{};

    if (req.headers.contains("content-type")) {
        std::string content_type = req.headers.at("content-type");
        boundary = netkit::http::utility::extract_boundary(content_type);
    }

    netkit::http::utility::async_multipart_reader reader{*req.body, boundary};
    netkit::http::utility::async_multipart_part part;

    std::vector<std::string> keys;

    bool pending_icon = false;
    bool pending_hidden = false;

    while (keys.size() < MAX_FILES_PER_REQUEST && co_await reader.next(part)) {
        if (part.filename.empty()) {
            std::string value;
            char buffer[256];
            while (true) {
                auto result = co_await part.data->read(buffer, sizeof(buffer));

                if (result.get_bytes_read() > 0) {
                    value.append(buffer, result.get_bytes_read());
                }

                if (result.get_status() == netkit::body::read_status::eof) {
                    break;
                }

                if (result.get_status() == netkit::body::read_status::error) {
                    throw std::runtime_error{"encountered an error"};
                }
            }

            if (part.name == "hidden") {
                pending_hidden = (value == "1");
            } else {
                pending_icon = (value == "1");
            }
            continue;
        }

        auto key = co_await save_and_start_render(part, pending_icon, pending_hidden);
        pending_icon = false;
        pending_hidden = false;

        if (key.has_value()) {
            keys.push_back(*key);
        }
    }

    if (keys.empty()) {
        std::cerr << "No multipart\n";
    }

    co_return keys;
}

netkit::io::task<netkit::http::server::async_response>
get_render_banner(const netkit::http::server::async_request& req) {
    netkit::http::server::async_response resp;
    resp.content_type = "application/json";

    nlohmann::json ret;

    if (req.method != "POST") {
        ret["error"] = "Invalid method";
        resp.http_status = 400;
        resp.body = netkit::body::make_body<netkit::body::async_buffer_body>(ret.dump());
        co_return resp;
    }

    std::vector<std::string> keys = co_await render_banners(req);

    if (keys.empty()) {
        ret["error"] = "No files uploaded";
        resp.http_status = 400;
        resp.body = netkit::body::make_body<netkit::body::async_buffer_body>(ret.dump());
        co_return resp;
    }

    ret["render_ids"] = keys;

    resp.body = netkit::body::make_body<netkit::body::async_buffer_body>(ret.dump());

    co_return resp;
}

netkit::io::task<netkit::http::server::async_response>
get_banner_index(const netkit::http::server::async_request& req) {
    netkit::http::server::async_response resp;
    resp.content_type = "application/json";

    std::string key = std::filesystem::path(req.endpoint).filename().string();

    std::string filename;

    {
        std::lock_guard<std::mutex> lock(banner_trackers_mutex);

        auto it = banner_trackers.find(key);
        if (it == banner_trackers.end()) {
            nlohmann::json ret;
            ret["error"] = "Invalid request or server error";
            resp.http_status = 400;
            resp.body = netkit::body::make_body<netkit::body::async_buffer_body>(ret.dump());
            co_return resp;
        }

        filename = it->second.actual_filename;
    }

    if (!std::filesystem::is_regular_file(filename)) {
        nlohmann::json ret;
        ret["error"] = "Invalid request or server error";
        resp.http_status = 400;
        resp.body = netkit::body::make_body<netkit::body::async_buffer_body>(ret.dump());
        co_return resp;
    }

    resp.body = netkit::body::make_body<netkit::body::async_file_body>(filename);
    resp.content_type = "video/mp4";
    resp.http_status = 200;

    co_return resp;
}

netkit::io::task<netkit::http::server::async_response>
get_recent_renders(const netkit::http::server::async_request& req) {
    netkit::http::server::async_response resp;
    resp.content_type = "application/json";
    resp.http_status = 200;

    struct entry {
        std::string key;
        std::string filename;
        std::int64_t uploaded_at{};
    };

    std::vector<entry> entries;

    {
        std::lock_guard<std::mutex> lock(banner_trackers_mutex);

        for (const auto& [key, tracker] : banner_trackers) {
            if (tracker.hidden) continue;
            if (tracker.render_status.load() != status::finished) continue;
            if (!std::filesystem::is_regular_file(tracker.actual_filename)) continue;

            entries.push_back({key, tracker.original_filename, tracker.uploaded_at});
        }
    }

    std::ranges::sort(entries, [](const entry& a, const entry& b) {
        return a.uploaded_at > b.uploaded_at;
    });

    if (entries.size() > MAX_RECENT_RENDERS) {
        entries.resize(MAX_RECENT_RENDERS);
    }

    nlohmann::json ret = nlohmann::json::array();
    for (const auto& e : entries) {
        ret.push_back({
            {"filename", e.filename},
            {"uploaded_at", e.uploaded_at},
            {"download_mp4", "/get/" + e.key},
        });
    }

    resp.body = netkit::body::make_body<netkit::body::async_buffer_body>(ret.dump());
    co_return resp;
}

netkit::io::task<netkit::http::server::async_response>
check_banner_status(const netkit::http::server::async_request& req, std::optional<std::size_t> len) {
    netkit::http::server::async_response resp;
    resp.content_type = "application/json";

    nlohmann::json ret;
    nlohmann::json in;

    if (req.method != "POST") {
        ret["error"] = "Invalid method";
        resp.http_status = 400;
        resp.body = netkit::body::make_body<netkit::body::async_buffer_body>(ret.dump());
        co_return resp;
    }

    if (req.content_type != "application/json") {
        ret["error"] = "Invalid content type";
        resp.http_status = 400;
        resp.body = netkit::body::make_body<netkit::body::async_buffer_body>(ret.dump());
        co_return resp;
    }

    try {
        auto data = co_await req.body->read_all(len);
        std::cout << data << "\n";
        in = nlohmann::json::parse(data);
    } catch (std::exception& e) {
        std::cerr << e.what() << "\n";

        ret["error"] = "Invalid JSON";
        resp.http_status = 400;
        resp.body = netkit::body::make_body<netkit::body::async_buffer_body>(ret.dump());
        co_return resp;
    }

    if (in.contains("id") == false || in.at("id").is_string() == false) {
        ret["error"] = "Invalid JSON (no id)";
        resp.http_status = 400;
        resp.body = netkit::body::make_body<netkit::body::async_buffer_body>(ret.dump());
        co_return resp;
    }

    std::string id = in["id"].get<std::string>();
    if (id.empty()) {
        ret["error"] = "Invalid JSON";
        resp.http_status = 400;
        resp.body = netkit::body::make_body<netkit::body::async_buffer_body>(ret.dump());
        co_return resp;
    }

    banner_tracker tracker;

    {
        std::lock_guard<std::mutex> lock(banner_trackers_mutex);

        auto it = banner_trackers.find(id);
        if (it == banner_trackers.end()) {
            ret["error"] = "Invalid ID or no render started";
            resp.http_status = 400;
            resp.body = netkit::body::make_body<netkit::body::async_buffer_body>(ret.dump());
            co_return resp;
        }

        tracker = it->second;
    }

    switch (tracker.render_status) {
        case status::processing:
            ret["status"] = "processing";
            resp.http_status = 200;
            resp.body = netkit::body::make_body<netkit::body::async_buffer_body>(ret.dump());
            co_return resp;
        case status::finished:
            ret["status"] = "finished";
            resp.http_status = 200;
            break;
        default: break;
    }

    if (!std::filesystem::is_regular_file(tracker.actual_filename)) {
        ret["error"] = "Server error (file doesn't exist)";
        resp.http_status = 500;
        resp.body = netkit::body::make_body<netkit::body::async_buffer_body>(ret.dump());
        co_return resp;
    }

    ret["download_mp4"] = "/get/" + tracker.key;

    resp.body = netkit::body::make_body<netkit::body::async_buffer_body>(ret.dump());
    co_return resp;
}