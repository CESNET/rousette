/*
 * Copyright (C) 2023 CESNET, https://photonics.cesnet.cz/
 *
 * Written by Tomáš Pecka <tomas.pecka@cesnet.cz>
 *
 */

#include "trompeloeil_doctest.h"
#include <experimental/iterator>
#include "http/utils.hpp"
#include "tests/pretty_printers.h"

using namespace std::string_literals;

namespace doctest {

template <>
struct StringMaker<rousette::http::ProtoAndHost> {
    static String convert(const rousette::http::ProtoAndHost& obj)
    {
        return ("ProtoAndHost{"s + obj.proto.value_or("nullopt") + ", " + obj.host.value_or("nullopt") + "}").c_str();
    }
};
}

TEST_CASE("Accept header")
{
    for (const auto& [input, expected] : {
             std::pair<std::string, std::vector<std::string>>{"*/*", {"*/*"}},
             {"text/*", {"text/*"}},
             {"text/plain", {"text/plain"}},
             {"teXt/PLaIn", {"text/plain"}},
             {"application/yang-data+json", {"application/yang-data+json"}},
             {"application/yang-data+xml+json", {}},
             {"application/yang-data+xml;q=0.5", {"application/yang-data+xml"}},
             {"application/yang-data+xml;q=0.52", {"application/yang-data+xml"}},
             {"application/yang-data+xml;q=1", {"application/yang-data+xml"}},
             {"*/*", {"*/*"}},
             {"*/haha", {}},
             {"*/*;q=1", {"*/*"}},
             {"* /*;q=1", {}},
             {"text/html, application/json", {"text/html", "application/json"}},
             {" text/html;q=0.8 , application/json;q=0.5", {"text/html", "application/json"}},
             {"invalidtype", {}},
             {"invalid//type", {}},
             {"invalid+type", {}},
             {"invalid / type", {}},
             {"", {}},
             {"text/*, text/plain, text/plain;format=flowed, */*", {"text/plain", "text/plain", "text/*", "*/*"}},
             {"application/vnd.example.v2+xml", {"application/vnd.example.v2+xml"}},
             {"text/*, application/json", {"application/json", "text/*"}},
             {"text/html; charset=utf-8", {"text/html"}},
             {"text/html; Charset=utf-8", {"text/html"}},
             {"application/json; q=0.8, text/plain; charset=utf-8", {"text/plain", "application/json"}},
             {"application/*json", {}},
             {"text/html; charset=", {}},
             {R"(text/html; charset="utf-8")", {"text/html"}},
             {"text/html; charset=utf-8, application/json; q=0.7", {"text/html", "application/json"}},
             {"text/html; q=0.9, text/plain; q=0.5", {"text/html", "text/plain"}},
             {"application/*; q=0.5, text/*; charset=utf-8", {"text/*", "application/*"}},
             {"application/xml; charset, q=0.7", {}},
             {"*/*;q=0.1, application/yang-data+xml;q=0.5,text/*;q=0.6", {"text/*", "application/yang-data+xml", "*/*"}},
             {"audio/*; q=0.2, audio/basic", {"audio/basic", "audio/*"}},
             {"text/plain; q=0.5, text/html,   text/x-dvi; q=0.8, text/x-c", {"text/html", "text/x-c", "text/x-dvi", "text/plain"}},
             {"audio/*; q=q, audio/basic", {}},
             {"application/xml; q=0.8, text/plain;q=0.9", {"text/plain", "application/xml"}},
             {"application/xml; q=0.8;q=1, text/plain;charset=utf-8;q=0.9", {"text/plain", "application/xml"}},
             {"  application/xml; q=0.8, text/plain   ;   charset=utf-8; q=0.9  ", {"text/plain", "application/xml"}},
             {"text/plain;q=1" + std::string(500, '0'), {}},
             {"text/plain;Q=1", {"text/plain"}},
         }) {
        CAPTURE(input);
        REQUIRE(rousette::http::parseAcceptHeader(input) == expected);
    };
}

TEST_CASE("Content-Type header")
{
    for (const auto& [input, expected] : {
             std::pair<std::string, std::optional<std::string>>{"application/yang-data+json", "application/yang-data+json"},
             {"Application/YANG-Data+JSON; Charset=utf-8", "application/yang-data+json"},
             {"application/yang-data+json;q=0", "application/yang-data+json"},
             {"text/plain, application/yang-data+xml", "application/yang-data+xml"},
             {"invalidtype", std::nullopt},
             {"", std::nullopt},
         }) {
        CAPTURE(input);
        REQUIRE(rousette::http::parseContentTypeHeader(input) == expected);
    }
}

TEST_CASE("Get Host from forwarded")
{
    using rousette::http::ProtoAndHost;
    REQUIRE(rousette::http::parseForwardedHeader("for=192.0.2.60;proto=https;by=203.0.113.43") == ProtoAndHost{"https", std::nullopt});
    REQUIRE(rousette::http::parseForwardedHeader("for=192.0.2.60;proto=http;host=example.net;by=203.0.113.43") == ProtoAndHost{"http"s, "example.net"s});
    REQUIRE(rousette::http::parseForwardedHeader("for=192.0.2.60;proto=https;by=203.0.113.43;host=example.net") == ProtoAndHost{"https"s, "example.net"s});
    REQUIRE(rousette::http::parseForwardedHeader("for=192.0.2.60;by=203.0.113.43;host=192.0.2.1") == ProtoAndHost{std::nullopt, "192.0.2.1"s});
    REQUIRE(rousette::http::parseForwardedHeader("for=192.0.2.60;proto=http;by=203.0.113.43;host=\"::1\"") == ProtoAndHost{"http", std::nullopt});
    REQUIRE(rousette::http::parseForwardedHeader("for=192.0.2.60;proto=https;by=203.0.113.43;host=\"::1\", proto=http;host=192.0.2.1;for=192.0.2.61") == ProtoAndHost{"http"s, "192.0.2.1"s});
    REQUIRE(rousette::http::parseForwardedHeader("for=192.0.2.60;by=203.0.113.43;host=\"[2001:db8::666]\"") == ProtoAndHost{std::nullopt, "[2001:db8::666]"s});
    REQUIRE(rousette::http::parseForwardedHeader("for=\"[2001:db8::1]:4711\";proto=https;host=\"example.net:8443\"") == ProtoAndHost{"https"s, "example.net:8443"s});
    REQUIRE(rousette::http::parseForwardedHeader("for=192.0.2.60;by=203.0.113.43;host=[2001:db8::666]") == ProtoAndHost{});
    REQUIRE(rousette::http::parseForwardedHeader("proto=https;host=example.net:8443") == ProtoAndHost{});
    REQUIRE(rousette::http::parseForwardedHeader("for=192.0.2.60;host=\"10.0.0.134\";proto=http") == ProtoAndHost{"http"s, "10.0.0.134"s});
    REQUIRE(rousette::http::parseForwardedHeader("for=\"192.0.2.60\";host=\"10.0.0.134\";proto=http") == ProtoAndHost{"http"s, "10.0.0.134"s});
    REQUIRE(rousette::http::parseForwardedHeader("for=192.0.2.60:4711;host=\"10.0.0.134\";proto=http") == ProtoAndHost{});
    REQUIRE(rousette::http::parseForwardedHeader("for=\"192.0.2.60:4711\";host=\"10.0.0.134\";proto=http") == ProtoAndHost{"http"s, "10.0.0.134"s});
    REQUIRE(rousette::http::parseForwardedHeader("for=[2001:db8::1];host=\"[2001:db8::2]\";proto=http") == ProtoAndHost{});
    REQUIRE(rousette::http::parseForwardedHeader("for=\"[2001:db8::1]\";host=\"[2001:db8::2]\";proto=http") == ProtoAndHost{"http"s, "[2001:db8::2]"s});
    REQUIRE(rousette::http::parseForwardedHeader("for=[2001:db8::1]:4711;host=\"[2001:db8::2]\";proto=http") == ProtoAndHost{});
    REQUIRE(rousette::http::parseForwardedHeader("for=\"[2001:db8::1]:4711\";host=\"[2001:db8::2]\";proto=http") == ProtoAndHost{"http"s, "[2001:db8::2]"s});
    REQUIRE(rousette::http::parseForwardedHeader("for=\"[2001:db8::1]\";host=\"[2001:db8::2]:8080\";proto=http") == ProtoAndHost{"http"s, "[2001:db8::2]:8080"s});
    REQUIRE(rousette::http::parseForwardedHeader("for=192.0.2.60;host=\"example.net\";proto=http") == ProtoAndHost{"http"s, "example.net"s});
    REQUIRE(rousette::http::parseForwardedHeader("for=192.0.2.60;host=10.0.0.134:8080;proto=http") == ProtoAndHost{});
    REQUIRE(rousette::http::parseForwardedHeader("for=192.0.2.60;host=\"10.0.0.134:8080\";proto=http") == ProtoAndHost{"http"s, "10.0.0.134:8080"s});
    REQUIRE(rousette::http::parseForwardedHeader("for=\"[2001:db8::1]\";host=[2001:db8::2]:8080;proto=http") == ProtoAndHost{});
    REQUIRE(rousette::http::parseForwardedHeader("for=_21L3Efvs;host=\"10.0.0.134\";proto=http") == ProtoAndHost{"http"s, "10.0.0.134"s});
    REQUIRE(rousette::http::parseForwardedHeader("by=_hidden;for=_21L3Efvs;host=\"10.0.0.134\";proto=http") == ProtoAndHost{"http"s, "10.0.0.134"s});
    REQUIRE(rousette::http::parseForwardedHeader("for=_xyz;proto=https;host=example.net, for=_21L3Efvs;host=\"10.0.0.134\";proto=http") == ProtoAndHost{"http"s, "10.0.0.134"s});
    // only the last element, added by the trusted proxy, is used; the earlier ones may come from the client
    REQUIRE(rousette::http::parseForwardedHeader("proto=https;host=evil.example, for=_21L3Efvs") == ProtoAndHost{});
    REQUIRE(rousette::http::parseForwardedHeader("proto=https;host=evil.example, for=_21L3Efvs;proto=http") == ProtoAndHost{"http"s, std::nullopt});
    REQUIRE(rousette::http::parseForwardedHeader("For=192.0.2.60;Proto=https;HOST=\"Example.NET:8443\"") == ProtoAndHost{"https"s, "Example.NET:8443"s});
    REQUIRE(rousette::http::parseForwardedHeader("host=first.example;HOST=second.example;proto=http") == ProtoAndHost{"http"s, "first.example"s});
    REQUIRE(rousette::http::parseForwardedHeader("HOST=first.example;host=second.example;proto=http") == ProtoAndHost{"http"s, "first.example"s});
    REQUIRE(rousette::http::parseForwardedHeader("host=first.example;proto=http;PROTO=https") == ProtoAndHost{"http"s, "first.example"s});
    REQUIRE(rousette::http::parseForwardedHeader("host=proto=https") == ProtoAndHost{});
    REQUIRE(rousette::http::parseForwardedHeader("") == ProtoAndHost{});

    // only http and https, case-insensitive
    REQUIRE(rousette::http::parseForwardedHeader("proto=HTTPS;host=example.net") == ProtoAndHost{"https"s, "example.net"s});
    REQUIRE(rousette::http::parseForwardedHeader("proto=javascript;host=example.net") == ProtoAndHost{std::nullopt, "example.net"s});
    REQUIRE(rousette::http::parseForwardedHeader("proto=\"\";host=example.net") == ProtoAndHost{std::nullopt, "example.net"s});

    // host must follow the Host header syntax (RFC 9110, sec. 7.2)
    REQUIRE(rousette::http::parseForwardedHeader("proto=http;host=\"evil.example/x?\"") == ProtoAndHost{"http"s, std::nullopt});
    REQUIRE(rousette::http::parseForwardedHeader("proto=http;host=\"user@example.net\"") == ProtoAndHost{"http"s, std::nullopt});
    REQUIRE(rousette::http::parseForwardedHeader("proto=http;host=\"example.net:80a\"") == ProtoAndHost{"http"s, std::nullopt});
    REQUIRE(rousette::http::parseForwardedHeader("proto=http;host=\"exa mple.net\"") == ProtoAndHost{"http"s, std::nullopt});
    REQUIRE(rousette::http::parseForwardedHeader("proto=http;host=\"\xff\"") == ProtoAndHost{"http"s, std::nullopt});
    REQUIRE(rousette::http::parseForwardedHeader("proto=http;host=\"\"") == ProtoAndHost{"http"s, std::nullopt});
    REQUIRE(rousette::http::parseForwardedHeader("proto=http;host=\"[2001:db8::2\"") == ProtoAndHost{"http"s, std::nullopt});
    REQUIRE(rousette::http::parseForwardedHeader("proto=http;host=\"[example.net]\"") == ProtoAndHost{"http"s, std::nullopt});
    REQUIRE(rousette::http::parseForwardedHeader("proto=http;host=\"ex%41mple.net\"") == ProtoAndHost{"http"s, "ex%41mple.net"s});
    REQUIRE(rousette::http::parseForwardedHeader("proto=http;host=\"[::1]:\"") == ProtoAndHost{"http"s, "[::1]:"s});
}
