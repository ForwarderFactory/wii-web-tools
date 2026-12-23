#pragma once

#include <filesystem>

const std::filesystem::path RENDERS_INDEX_FILE = std::filesystem::temp_directory_path() / "wii-banner-renderer/renders_index.json";
constexpr auto CLEANUP_INTERVAL = std::chrono::hours(1);
constexpr auto RENDER_TTL = std::chrono::hours(24 * 14);
const std::filesystem::path TEMP_DIRECTORY = std::filesystem::temp_directory_path() / "wii-banner-renderer";

constexpr std::size_t MAX_FILES_PER_REQUEST = 5;
constexpr std::size_t MAX_RECENT_RENDERS = 24;

bool run_wbr(const std::filesystem::path& output_file,
             const std::filesystem::path& output_video,
             bool add_icon);

netkit::io::task<netkit::http::server::async_response>
get_banner_renderer_index(const netkit::http::server::async_request& req);

netkit::io::task<netkit::http::server::async_response>
get_render_banner(const netkit::http::server::async_request& req);

netkit::io::task<netkit::http::server::async_response>
check_banner_status(const netkit::http::server::async_request& req, std::optional<std::size_t> len);

netkit::io::task<netkit::http::server::async_response>
get_recent_renders(const netkit::http::server::async_request& req);

netkit::io::task<netkit::http::server::async_response>
get_banner_index(const netkit::http::server::async_request& req);

void load_renders_index();
[[noreturn]] void cleanup_old_renders();