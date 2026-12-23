#pragma once

#include <netkit/http/async_server.hpp>

netkit::io::task<netkit::http::server::async_response>
get_handle_dol(const netkit::http::server::async_request& req, std::optional<std::size_t> len);

netkit::io::task<netkit::http::server::async_response>
get_dol_builder_index(const netkit::http::server::async_request& req);