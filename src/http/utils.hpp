/*
 * Copyright (C) 2016-2021 CESNET, https://photonics.cesnet.cz/
 *
 * Written by Jan Kundrát <jan.kundrat@cesnet.cz>
 *
 */

#include <functional>
#include <nghttp2/asio_http2_server.h>
#include <optional>

namespace rousette::http {

struct ProtoAndHost {
    std::optional<std::string> proto;
    std::optional<std::string> host;

    bool operator==(const ProtoAndHost&) const = default;
};

std::string peer_from_request(const nghttp2::asio_http2::server::request& req);
std::vector<std::string> parseAcceptHeader(const std::string& headerValue);
std::optional<std::string> parseContentTypeHeader(const std::string& headerValue);
ProtoAndHost parseForwardedHeader(const std::string& headerValue);
std::optional<std::string> parseUrlPrefix(const nghttp2::asio_http2::header_map& headers);
std::optional<std::string> getHeaderValue(const nghttp2::asio_http2::header_map& headers, const std::string& header);

constexpr std::size_t maxRequestBodySize = 8 * 1024 * 1024;
void readBody(const nghttp2::asio_http2::server::request& req, std::size_t maxSize, std::function<void(std::string)> onComplete, std::function<void()> onTooBig);
}
