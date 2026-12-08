/*
 * Copyright (C) 2016-2021 CESNET, https://photonics.cesnet.cz/
 *
 * Written by Jan Kundrát <jan.kundrat@cesnet.cz>
 *
 */

#include <boost/fusion/adapted/std_pair.hpp>
#include <boost/fusion/adapted/struct/adapt_struct.hpp>
#include <boost/lexical_cast.hpp>
#include <boost/spirit/home/x3.hpp>
#include <charconv>
#include <spdlog/spdlog.h>
#include "http/utils.hpp"

namespace {
struct Mime {
    std::string mediaType;
    std::string mediaSubtype;
};

struct MediaType {
    Mime mime;
    std::vector<std::pair<std::string, std::string>> parameters;

    double qValue() const
    {
        if (auto it = std::find_if(parameters.begin(), parameters.end(), [](const auto& kv) {
                return kv.first == "q";
            });
            it != parameters.end()) {
            return std::stod(it->second);
        }
        return 1; // default q value
    };
};
}

BOOST_FUSION_ADAPT_STRUCT(Mime, mediaType, mediaSubtype);
BOOST_FUSION_ADAPT_STRUCT(MediaType, mime, parameters);

namespace rousette::http {

/** @short Reasonably unique, but free-form string for identifying client connections */
std::string peer_from_request(const nghttp2::asio_http2::server::request& req)
{
    std::string peer = boost::lexical_cast<std::string>(req.remote_endpoint());
    if (auto forwarded = req.header().find("forwarded"); forwarded != req.header().end()) {
        peer += '(' + forwarded->second.value + ')';
    }
    return peer;
}

namespace {
/** @short Parses a list of media types with parameters, as in the Accept header. The type, subtype and parameter names are lowercased.
 *
 * @return nullopt for invalid header values
 */
std::optional<std::vector<MediaType>> parseMediaTypes(const std::string& headerValue)
{
    namespace x3 = boost::spirit::x3;

    const auto identifier = x3::rule<class identifier, std::string>{"identifier"} = x3::alpha >> *(x3::alnum | x3::char_("-") | x3::char_("."));
    const auto decimal = x3::rule<class decimal, std::string>{"decimal"} = -x3::char_("-") >> +x3::digit >> -(x3::char_(".") >> *x3::digit);
    const auto quotedString = x3::rule<class quotedString, std::string>{"quotedString"} = '"' >> *('\\' >> x3::char_ | ~x3::char_('"')) >> '"';

    // RFC 7231, section 3.1.1.1
    const auto param = x3::rule<class param, std::pair<std::string, std::string>>{"param"} = ((x3::string("q") | x3::string("Q")) >> "=" >> decimal) | ((identifier - (x3::char_("q") | "Q")) >> "=" >> (quotedString | identifier));
    const auto parameters = x3::rule<class parameters, std::vector<std::pair<std::string, std::string>>>{"parameters"} = *(x3::omit[*x3::space >> ";" >> *x3::space] >> param);

    const auto mimeWildcard = x3::rule<class mimeWildcard, std::string>{"mimeWildcard"} = x3::string("*");
    const auto mimeSubtype = x3::rule<class mimeSubtype, std::string>{"mimeSubtype"} = identifier >> -(x3::char_("+") >> identifier) | mimeWildcard;
    const auto mimeType = x3::rule<class mimeType, std::string>{"mimeType"} = identifier;
    const auto mime = x3::rule<class mimeType, Mime>{"mime"} = mimeWildcard >> "/" >> mimeWildcard | mimeType >> "/" >> (mimeSubtype | mimeWildcard);

    // RFC 9110, section 12.5.1
    const auto oneItem = x3::rule<class oneItem, MediaType>{"oneItem"} = mime >> parameters;
    const auto acceptGrammar = x3::rule<class grammar, std::vector<MediaType>>{"acceptGrammar"} = x3::omit[*x3::space] >> oneItem % (*x3::space >> "," >> *x3::space);

    auto iter = std::begin(headerValue);
    auto end = std::end(headerValue);

    std::vector<MediaType> mediaTypes;
    if (!x3::parse(iter, end, acceptGrammar >> x3::omit[*x3::space] >> x3::eoi, mediaTypes)) {
        return std::nullopt;
    }

    // The type, subtype, and parameter name tokens are case-insensitive. (RFC 7231, sec 3.1.1.1)
    for (auto& e : mediaTypes) {
        std::transform(e.mime.mediaType.begin(), e.mime.mediaType.end(), e.mime.mediaType.begin(), ::tolower);
        std::transform(e.mime.mediaSubtype.begin(), e.mime.mediaSubtype.end(), e.mime.mediaSubtype.begin(), ::tolower);
        for (auto& param : e.parameters) {
            std::transform(param.first.begin(), param.first.end(), param.first.begin(), ::tolower);
        }
    }

    return mediaTypes;
}
}

/** @short Returns a vector of media types (strings) parsed from accept header sorted by preference (quality) descending (excluding q=0 entries)
 *
 * @return empty vector for invalid header values, otherwise sorted vector by quality descending (also order is kept for same quality entries)
 */
std::vector<std::string> parseAcceptHeader(const std::string& headerValue)
{
    auto parsed = parseMediaTypes(headerValue);
    if (!parsed) {
        return {};
    }
    auto& mediaTypes = *parsed;

    for (const auto& e : mediaTypes) {
        for (const auto& param : e.parameters) {
            if (param.first == "q") {
                try {
                    std::stod(param.second); // if q parameter contains an number not representable as a double then the header is invalid
                } catch (const std::out_of_range&) {
                    return {};
                }
            }
        }
    }

    // remove q=0 entries
    mediaTypes.erase(std::remove_if(mediaTypes.begin(), mediaTypes.end(), [](const auto& e) { return e.qValue() == 0; }), mediaTypes.end());

    // sort by quality and preference descending; if two types share the same quality then prefer the most specific one. If they share same quality and "specificity" then prefer the first so we can have stable tests
    std::stable_sort(mediaTypes.begin(), mediaTypes.end(), [](const auto& a, const auto& b) {
        if (a.qValue() != b.qValue()) {
            return a.qValue() > b.qValue();
        }

        if (a.mime.mediaType == "*") {
            return false;
        } else if (b.mime.mediaType == "*") {
            return true;
        } else if (a.mime.mediaSubtype == "*") {
            return false;
        } else if (b.mime.mediaSubtype == "*") {
            return true;
        }

        return false;
    });

    std::vector<std::string> res;
    res.reserve(mediaTypes.size());
    std::transform(mediaTypes.begin(), mediaTypes.end(), std::back_inserter(res), [](const auto& e) {
        return e.mime.mediaType + "/" + e.mime.mediaSubtype;
    });
    return res;
}

/** @short Returns the media type (a string) from the Content-Type header
 *
 * Content-Type is a single media type. A list is an error, but the last one is used as recipients often do (RFC 9110, sec. 8.3).
 *
 * @return nullopt for invalid header values
 */
std::optional<std::string> parseContentTypeHeader(const std::string& headerValue)
{
    auto mediaTypes = parseMediaTypes(headerValue);
    if (!mediaTypes) {
        return std::nullopt;
    }

    if (mediaTypes->size() > 1) {
        spdlog::trace("Multiple content-type entries found");
    }
    return mediaTypes->back().mime.mediaType + "/" + mediaTypes->back().mime.mediaSubtype;
}

namespace {
/** @short Is this a valid value of the Host header, i.e., uri-host [ ":" port ]? (RFC 9110, sec. 7.2 and RFC 3986, sec. 3.2.2) */
bool isValidHost(const std::string& host)
{
    namespace x3 = boost::spirit::x3;

    const auto digit = x3::char_("0-9");
    const auto hexdig = x3::char_("0-9a-fA-F");
    const auto unreserved = x3::char_("a-zA-Z0-9") | x3::char_('-') | x3::char_("._~");
    const auto subDelims = x3::char_("!$&'()*+,;=");
    const auto pctEncoded = x3::char_('%') >> hexdig >> hexdig;

    // The IP-literal is not checked for being a valid IPv6 address, only for characters that cannot alter the structure of the URL
    const auto ipLiteral = x3::char_('[') >> +(hexdig | x3::char_(':') | x3::char_('.')) >> x3::char_(']');
    const auto regName = +(unreserved | pctEncoded | subDelims);
    const auto hostGrammar = (ipLiteral | regName) >> -(x3::char_(':') >> *digit);

    return x3::parse(std::begin(host), std::end(host), hostGrammar >> x3::eoi);
}
}

ProtoAndHost parseForwardedHeader(const std::string& headerValue)
{
    namespace x3 = boost::spirit::x3;

    const auto tchar = x3::alnum | x3::char_("-") | x3::char_("!#$%&'*+.^_`|~");
    const auto token = x3::rule<class token, std::string>{"token"} = +tchar;
    const auto quotedString = x3::rule<class quotedString, std::string>{"quotedString"} = '"' >> *('\\' >> x3::char_ | ~x3::char_('"')) >> '"';
    const auto value = x3::rule<class value, std::string>{"value"} = token | quotedString;

    const auto lowercase = [](auto& ctx) { std::transform(x3::_attr(ctx).begin(), x3::_attr(ctx).end(), x3::_attr(ctx).begin(), ::tolower); };
    const auto lowerToken = x3::rule<class lowerToken, std::string>{"lowerToken"} %= token[lowercase];

    const auto forwardedPair = x3::rule<class forwardedPair, std::pair<std::string, std::string>>{"forwardedPair"} = lowerToken >> '=' >> value;
    const auto forwarded = x3::rule<class singleForwarded, std::map<std::string, std::string>>{"forwarded"} = forwardedPair % ";";
    const auto forwardedList = x3::rule<class grammar, std::vector<std::map<std::string, std::string>>>{"forwardedList"} = forwarded % (x3::omit[*x3::space] >> ',' >> x3::omit[*x3::space]);

    std::vector<std::map<std::string, std::string>> forwardedKvPairs;
    if (!x3::parse(std::begin(headerValue), std::end(headerValue), forwardedList >> x3::eoi, forwardedKvPairs)) {
        return {};
    }

    ProtoAndHost res;

    /* Every proxy appends its own element, so only the last one comes from the trusted reverse proxy in front of us.
     * The earlier ones may have been sent by the client. (RFC 7239, sec. 4 and 8.1) */
    const auto& lastElement = forwardedKvPairs.back();
    // The values end up in URLs that we generate, so they must be what they claim to be.
    if (auto it = lastElement.find("proto"); it != lastElement.end()) {
        auto proto = it->second;
        std::transform(proto.begin(), proto.end(), proto.begin(), ::tolower);
        if (proto == "http" || proto == "https") {
            res.proto = proto;
        }
    }
    if (auto it = lastElement.find("host"); it != lastElement.end() && isValidHost(it->second)) {
        res.host = it->second;
    }

    return res;
}

std::optional<std::string> getHeaderValue(const nghttp2::asio_http2::header_map& headers, const std::string& header)
{
    auto it = headers.find(header);
    if (it == headers.end()) {
        return std::nullopt;
    }

    return it->second.value;
}

std::optional<std::string> parseUrlPrefix(const nghttp2::asio_http2::header_map& headers)
{
    if (auto forward = getHeaderValue(headers, "forwarded")) {
        auto [proto, host] = http::parseForwardedHeader(*forward);
        if (!proto || !host) {
            return std::nullopt;
        }

        return *proto + "://" + *host;
    }

    return std::nullopt;
}

/** @short Collect the request body and trigger the callback once completed. Handles too big bodies.
 *
 * A body larger than maxSize is rejected via onTooBig callback, either right away if Content-Length says so,
 * or once the received data cross the limit. The rest of such a body is ignored.
 */
void readBody(const nghttp2::asio_http2::server::request& req, std::size_t maxSize, std::function<void(std::string)> onComplete, std::function<void()> onTooBig)
{
    if (auto it = req.header().find("content-length"); it != req.header().end()) {
        const auto& value = it->second.value;
        std::size_t length;
        auto [_, ec] = std::from_chars(value.data(), value.data() + value.size(), length);
        if (ec != std::errc{} || length > maxSize) {
            onTooBig();
            return;
        }
    }

    req.on_data([maxSize, onComplete = std::move(onComplete), onTooBig = std::move(onTooBig), peer = peer_from_request(req), body = std::string{}, tooBig = false](const uint8_t* data, std::size_t length) mutable {
        if (tooBig) {
            return;
        }

        if (length > 0) { // there are still some data to be read
            if (body.size() + length > maxSize) {
                tooBig = true;
                body = std::string{};
                onTooBig();
                return;
            }

            body.append(reinterpret_cast<const char*>(data), length);
            return;
        }

        spdlog::trace("{}: HTTP payload: {}", peer, body);
        onComplete(std::move(body));
    });
}
}
