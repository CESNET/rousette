/*
 * Copyright (C) 2023 CESNET, https://photonics.cesnet.cz/
 *
 * Written by Tomáš Pecka <tomas.pecka@cesnet.cz>
 * Written by Jan Kundrát <jan.kundrat@cesnet.cz>
 *
 */

#include <libyang-cpp/Time.hpp>
#include "aux-utils.h"
#include "restconf/utils/sysrepo.h"
#include "restconf_utils.h"
#include "sysrepo-cpp/Session.hpp"

using namespace std::string_literals;
namespace ng = nghttp2::asio_http2;
namespace ng_client = ng::client;

namespace {
std::string serverAddressAndPort(const std::string& server_address, const std::string& server_port) {
    return "http://["s + server_address + "]" + ":" + server_port;
}
}

Response::Response(int statusCode, const Response::Headers& headers, const std::string& data)
    : Response(statusCode, transformHeaders(headers), data)
{
}

Response::Response(int statusCode, const ng::header_map& headers, const std::string& data)
    : statusCode(statusCode)
    , headers(headers)
    , data(data)
{
}

bool Response::equalStatusCodeAndHeaders(const Response& o) const
{
    // Skipping 'date' header. Its value will not be reproducible in simple tests
    ng::header_map myHeaders(headers);
    ng::header_map otherHeaders(o.headers);
    myHeaders.erase("date");
    otherHeaders.erase("date");

    return statusCode == o.statusCode && std::equal(myHeaders.begin(), myHeaders.end(), otherHeaders.begin(), otherHeaders.end(), [](const auto& a, const auto& b) {
               return a.first == b.first && a.second.value == b.second.value; // Skipping 'sensitive' field from ng::header_value which does not seem important for us.
           });
}

bool Response::operator==(const Response& o) const
{
    return equalStatusCodeAndHeaders(o) && data == o.data;
}

ng::header_map Response::transformHeaders(const Response::Headers& headers)
{
    ng::header_map res;
    std::transform(headers.begin(), headers.end(), std::inserter(res, res.end()), [](const auto& h) -> std::pair<std::string, ng::header_value> { return {h.first, {h.second, false}}; });
    return res;
}

Response clientRequest(const std::string& server_address,
                       const std::string& server_port,
                       const std::string& method,
                       const std::string& uri,
                       const std::string& data,
                       const std::map<std::string, std::string>& headers,
                       const boost::posix_time::time_duration timeout)
{
    // The callbacks write into these. When an exception escapes io_service.run(), the session is only destroyed
    // together with the io_service's pending operations, and it invokes the callbacks then, so declare these first.
    std::ostringstream oss;
    ng::header_map resHeaders;
    std::optional<int> statusCode;
    uint32_t closeCode = NGHTTP2_NO_ERROR;

    boost::asio::io_service io_service;
    auto client = std::make_shared<ng_client::session>(io_service, server_address, server_port);
    client->read_timeout(timeout);

    client->on_connect([&](auto) {
        boost::system::error_code ec;

        ng::header_map reqHeaders;
        for (const auto& [name, value] : headers) {
            reqHeaders.insert({name, {value, false}});
        }

        auto req = client->submit(ec, method, serverAddressAndPort(server_address, server_port) + uri, data, reqHeaders);
        req->on_response([&](const ng_client::response& res) {
            res.on_data([&oss](const uint8_t* data, std::size_t len) {
                oss.write(reinterpret_cast<const char*>(data), len);
            });
            statusCode = res.status_code();
            resHeaders = res.header();
        });
        req->on_close([&closeCode, maybeClient = std::weak_ptr<ng_client::session>{client}](uint32_t code) {
            closeCode = code;
            if (auto client = maybeClient.lock()) {
                client->shutdown();
            }
        });
    });
    client->on_error([](const boost::system::error_code& ec) {
        throw std::runtime_error{"HTTP client error: " + ec.message()};
    });
    io_service.run();

    if (!statusCode) {
        throw std::runtime_error{"HTTP stream closed without a response: "s + nghttp2_http2_strerror(closeCode)};
    }

    return {*statusCode, resHeaders, oss.str()};
}

UniqueResource manageNacm(sysrepo::Session session)
{
    return make_unique_resource(
        [session]() mutable {
            session.switchDatastore(sysrepo::Datastore::Running);
            session.copyConfig(sysrepo::Datastore::Startup, "ietf-netconf-acm");
        },
        [session]() mutable {
            session.switchDatastore(sysrepo::Datastore::Running);

            /* cleanup running DS of ietf-netconf-acm module
               because it contains XPaths to other modules that we
               can't uninstall because the running DS content would be invalid
             */
            session.copyConfig(sysrepo::Datastore::Startup, "ietf-netconf-acm");
        });
}

void setupRealNacm(sysrepo::Session session)
{
    session.switchDatastore(sysrepo::Datastore::Running);
    session.setItem("/ietf-netconf-acm:nacm/enable-external-groups", "false");
    session.setItem("/ietf-netconf-acm:nacm/groups/group[name='optics']/user-name[.='dwdm']", "");
    session.setItem("/ietf-netconf-acm:nacm/groups/group[name='yangnobody']/user-name[.='yangnobody']", "");
    session.setItem("/ietf-netconf-acm:nacm/groups/group[name='norules']/user-name[.='norules']", "");

    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/group[.='yangnobody']", "");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='10']/module-name", "ietf-system");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='10']/action", "permit");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='10']/access-operations", "read");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='10']/path", "/ietf-system:system/contact");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='11']/module-name", "ietf-system");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='11']/action", "permit");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='11']/access-operations", "read");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='11']/path", "/ietf-system:system/hostname");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='12']/module-name", "ietf-system");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='12']/action", "permit");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='12']/access-operations", "read");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='12']/path", "/ietf-system:system/location");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='13']/module-name", "example");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='13']/action", "permit");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='13']/access-operations", "read");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='14']/module-name", "ietf-restconf-monitoring");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='14']/action", "permit");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='14']/access-operations", "read");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='15']/module-name", "example-delete");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='15']/action", "permit");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='15']/access-operations", "read");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='15']/path", "/example-delete:immutable");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='16']/module-name", "ietf-subscribed-notifications");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='16']/action", "permit");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='16']/access-operations", "exec");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='16']/rpc-name", "establish-subscription");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='17']/module-name", "ietf-subscribed-notifications");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='17']/action", "permit");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='17']/access-operations", "read");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='17']/path", "/ietf-subscribed-notifications:filters");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='18']/module-name", "ietf-yang-push");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='18']/action", "permit");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='18']/access-operations", "read");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='18']/path", "/ietf-subscribed-notifications:filters");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='99']/module-name", "*");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='anon rule']/rule[name='99']/action", "deny");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='dwdm rule']/group[.='optics']", "");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='dwdm rule']/rule[name='1']/module-name", "ietf-system");
    session.setItem("/ietf-netconf-acm:nacm/rule-list[name='dwdm rule']/rule[name='1']/action", "permit"); // overrides nacm:default-deny-* rules in ietf-system model
    session.applyChanges();
}

SSEClient::SSEClient(
    boost::asio::io_service& io,
    const std::string& server_address,
    const std::string& server_port,
    std::counting_semaphore<>& requestSent,
    const RestconfNotificationWatcher& eventWatcher,
    const std::string& uri,
    const std::map<std::string, std::string>& headers,
    const int expectedHttpStatus,
    const std::chrono::seconds silenceTimeout,
    const ReportIgnoredLines reportIgnoredLines)
    : client(std::make_shared<ng_client::session>(io, server_address, server_port))
    , t(io, std::chrono::seconds(silenceTimeout))
{
    ng::header_map reqHeaders;
    for (const auto& [name, value] : headers) {
        reqHeaders.insert({name, {value, false}});
    }

    // shutdown the client after a period of no traffic
    t.async_wait([maybeClient = std::weak_ptr<ng_client::session>{client}](const boost::system::error_code& ec) {
        if (ec == boost::asio::error::operation_aborted) {
            return;
        }
        if (auto client = maybeClient.lock()) {
            client->shutdown();
        }
    });

    client->on_connect([&, uri, reqHeaders, silenceTimeout, server_address, server_port, reportIgnoredLines, expectedHttpStatus](auto) {
        boost::system::error_code ec;

        auto req = client->submit(ec, "GET", serverAddressAndPort(server_address, server_port) + uri, "", reqHeaders);
        req->on_response([&, silenceTimeout, reportIgnoredLines, expectedHttpStatus](const ng_client::response& res) {
            requestSent.release();
            REQUIRE(res.status_code() == expectedHttpStatus);
            res.on_data([&, silenceTimeout, reportIgnoredLines](const uint8_t* data, std::size_t len) {
                dataBuffer.append(std::string(reinterpret_cast<const char*>(data), len));
                parseEvents(eventWatcher, reportIgnoredLines);
                t.expires_after(std::chrono::seconds(silenceTimeout));
            });
        });

        req->on_close([maybeClient = std::weak_ptr<ng_client::session>{client}](auto) {
            if (auto client = maybeClient.lock()) {
                client->shutdown();
            }
        });
    });

    client->on_error([&](const boost::system::error_code& ec) {
        throw std::runtime_error{"HTTP client error: " + ec.message()};
    });
}

void SSEClient::parseEvents(const RestconfNotificationWatcher& eventWatcher, const ReportIgnoredLines reportIgnoredLines)
{
    static const std::string dataPrefix = "data:";
    static const std::string ignorePrefix = ":";

    // Lines end with CRLF, LF or CR [1]. Turn them all into LF, except for a CR at the very end whose LF might still be on its way.
    // [1] https://html.spec.whatwg.org/multipage/server-sent-events.html#parsing-an-event-stream
    for (std::size_t i = 0; (i = dataBuffer.find('\r', i)) != std::string::npos && i + 1 < dataBuffer.size();) {
        if (dataBuffer[i + 1] == '\n') {
            dataBuffer.erase(i, 1);
        } else {
            dataBuffer[i] = '\n';
        }
    }

    std::size_t pos = 0;
    constexpr auto EVENT_SEPARATOR = "\n\n";

    while ((pos = dataBuffer.find(EVENT_SEPARATOR)) != std::string::npos) {
        // extract event
        auto rawEvent = dataBuffer.substr(0, pos + std::char_traits<char>::length(EVENT_SEPARATOR));
        std::istringstream stream(rawEvent);
        dataBuffer.erase(0, pos + std::char_traits<char>::length(EVENT_SEPARATOR));

        // split on newlines
        std::string line;
        std::string event;
        while (std::getline(stream, line)) {
            if (line.starts_with(ignorePrefix) && reportIgnoredLines == ReportIgnoredLines::Yes) {
                eventWatcher.commentEvent(line);
            } else if (line.starts_with(ignorePrefix)) {
                continue;
            } else if (line.starts_with(dataPrefix)) {
                auto value = line.substr(dataPrefix.size());
                if (value.starts_with(' ')) {
                    value.erase(0, 1);
                }
                event += value + '\n';
            } else if (line.empty() && !event.empty()) {
                event.pop_back(); // the LF after the last data line
                eventWatcher.dataEvent(event);
                event.clear();
            } else if (line.empty()) {
                continue;
            } else {
                CAPTURE(rawEvent);
                FAIL("Unprefixed response");
            }
        }
    }
}

void createNamedSubtreeFilter(sysrepo::Session& session, const std::string& path, const std::string& xmlContent)
{
    rousette::restconf::ScopedDatastoreSwitch dsSwitch(session, sysrepo::Datastore::Running);
    auto createdNodes = session.getContext().newPath2(path, xmlContent);
    session.editBatch(*createdNodes.createdParent, sysrepo::DefaultOperation::Merge);
    session.applyChanges();
}

EstablishSubscriptionResult establishSubscription(
    const std::string& serverAddress,
    const std::string& serverPort,
    const libyang::Context& ctx,
    const libyang::DataFormat rpcEncoding,
    const std::optional<std::pair<std::string, std::string>>& rpcRequestAuthHeader,
    const std::optional<std::string>& encodingLeafValue,
    const std::variant<SubscribedNotifications, YangPushOnChange, YangPushPeriodic>& params)
{
    using namespace std::chrono_literals;

    constexpr auto jsonPrefix = "ietf-subscribed-notifications";
    constexpr auto xmlNamespace = "urn:ietf:params:xml:ns:yang:ietf-subscribed-notifications";

    auto stopTime = libyang::yangTimeFormat(std::chrono::system_clock::now() + 5s, libyang::TimezoneInterpretation::Local);
    std::map<std::string, std::string> requestHeaders;
    ng::header_map expectedHeaders;

    if (rpcRequestAuthHeader) {
        requestHeaders.insert(*rpcRequestAuthHeader);
    }

    // add the forwarded header
    static const auto FORWARD_PROTO = "http";
    static const auto FORWARD_HOST = "["s + serverAddress + "]:" + serverPort;
    requestHeaders.emplace("forwarded", "proto="s + FORWARD_PROTO + ";host=\""s + FORWARD_HOST + "\"");

    std::optional<libyang::DataNode> envelope;
    auto rpcTree = ctx.newPath("/ietf-subscribed-notifications:establish-subscription");
    rpcTree.newPath("stop-time", stopTime);

    if (encodingLeafValue) {
        rpcTree.newPath("encoding", *encodingLeafValue);
    }

    if (std::holds_alternative<SubscribedNotifications>(params)) {
        const auto& sn = std::get<SubscribedNotifications>(params);
        rpcTree.newPath("stream", sn.stream);

        if (std::holds_alternative<FilterXPath>(sn.filter)) {
            rpcTree.newPath("stream-xpath-filter", std::get<FilterXPath>(sn.filter).xpath);
        } else if (std::holds_alternative<libyang::DataNode>(sn.filter)) {
            rpcTree.newPath2("stream-subtree-filter", std::get<libyang::DataNode>(sn.filter));
        } else if (std::holds_alternative<FilterName>(sn.filter)) {
            rpcTree.newPath("stream-filter-name", std::get<FilterName>(sn.filter).name);
        }

        if (sn.replayStartTime) {
            rpcTree.newPath("replay-start-time", libyang::yangTimeFormat(*sn.replayStartTime, libyang::TimezoneInterpretation::Local));
        }
    } else if (std::holds_alternative<YangPushOnChange>(params)) {
        const auto& yp = std::get<YangPushOnChange>(params);

        rpcTree.newPath("ietf-yang-push:datastore", rousette::restconf::datastoreToString(yp.datastore));
        rpcTree.newPath("ietf-yang-push:on-change", std::nullopt);

        if (std::holds_alternative<FilterXPath>(yp.filter)) {
            rpcTree.newPath("ietf-yang-push:datastore-xpath-filter", std::get<FilterXPath>(yp.filter).xpath);
        } else if (std::holds_alternative<libyang::DataNode>(yp.filter)) {
            rpcTree.newPath2("ietf-yang-push:datastore-subtree-filter", std::get<libyang::DataNode>(yp.filter));
        } else if (std::holds_alternative<FilterName>(yp.filter)) {
            rpcTree.newPath("ietf-yang-push:selection-filter-ref", std::get<FilterName>(yp.filter).name);
        }

        if (yp.syncOnStart) {
            rpcTree.newPath("ietf-yang-push:on-change/sync-on-start", *yp.syncOnStart == sysrepo::SyncOnStart::Yes ? "true" : "false");
        }

        if (yp.dampeningPeriod) {
            const auto dampeningCentiseconds = std::chrono::duration_cast<std::chrono::duration<std::chrono::milliseconds::rep, std::centi>>(*yp.dampeningPeriod);
            rpcTree.newPath("ietf-yang-push:on-change/dampening-period", std::to_string(dampeningCentiseconds.count()));
        }

        for (const auto& changeType : yp.excludedChangeTypes) {
            rpcTree.newPath("ietf-yang-push:on-change/excluded-change[.='" + changeType + "']");
        }
    } else if (std::holds_alternative<YangPushPeriodic>(params)) {
        const auto& yp = std::get<YangPushPeriodic>(params);
        const auto periodCentiseconds = std::chrono::duration_cast<std::chrono::duration<std::chrono::milliseconds::rep, std::centi>>(yp.period);

        rpcTree.newPath("ietf-yang-push:datastore", rousette::restconf::datastoreToString(yp.datastore));
        rpcTree.newPath("ietf-yang-push:periodic/period", std::to_string(periodCentiseconds.count()));

        if (std::holds_alternative<FilterXPath>(yp.filter)) {
            rpcTree.newPath("ietf-yang-push:datastore-xpath-filter", std::get<FilterXPath>(yp.filter).xpath);
        } else if (std::holds_alternative<libyang::DataNode>(yp.filter)) {
            rpcTree.newPath2("ietf-yang-push:datastore-subtree-filter", std::get<libyang::DataNode>(yp.filter));
        } else if (std::holds_alternative<FilterName>(yp.filter)) {
            rpcTree.newPath("ietf-yang-push:selection-filter-ref", std::get<FilterName>(yp.filter).name);
        }

        if (yp.anchorTime) {
            rpcTree.newPath("ietf-yang-push:periodic/anchor-time", libyang::yangTimeFormat(*yp.anchorTime, libyang::TimezoneInterpretation::Local));
        }
    }

    switch (rpcEncoding) {
    case libyang::DataFormat::JSON:
        requestHeaders.insert(CONTENT_TYPE_JSON);
        expectedHeaders = jsonHeaders;
        envelope = ctx.newOpaqueJSON({jsonPrefix, jsonPrefix, "input"}, std::nullopt);
        break;
    case libyang::DataFormat::XML:
        requestHeaders.insert(CONTENT_TYPE_XML);
        expectedHeaders = xmlHeaders;
        envelope = ctx.newOpaqueXML({xmlNamespace, jsonPrefix, "input"}, std::nullopt);
        break;
    default:
        FAIL("Unhandled libyang DataFormat");
        break;
    }

    // reconnect everything
    auto data = rpcTree.child();
    data->unlinkWithSiblings();
    envelope->insertChild(*data);

    auto body = *envelope->printStr(rpcEncoding, libyang::PrintFlags::Siblings);
    auto resp = clientRequest(serverAddress, serverPort, "POST", RESTCONF_OPER_ROOT "/ietf-subscribed-notifications:establish-subscription", body, requestHeaders, CLIENT_TIMEOUT);
    REQUIRE(resp.equalStatusCodeAndHeaders(Response{200, expectedHeaders, ""}));

    auto reply = ctx.newPath("/ietf-subscribed-notifications:establish-subscription");
    REQUIRE(reply.parseOp(resp.data, rpcEncoding, libyang::OperationType::ReplyRestconf).tree);

    auto idNode = reply.findPath("id", libyang::InputOutputNodes::Output);
    REQUIRE(idNode);

    auto urlNode = reply.findPath("ietf-restconf-subscribed-notifications:uri", libyang::InputOutputNodes::Output);
    REQUIRE(urlNode);

    // We are sending forwarded header with proto=FORWARD_PROTO and host=FORWARD_HOST
    // but the client expects only the URI path
    auto prefix = FORWARD_PROTO + "://"s + FORWARD_HOST;
    auto url = urlNode->asTerm().valueStr();
    REQUIRE(url.starts_with(prefix));
    url = url.erase(0, prefix.length());

    std::optional<sysrepo::NotificationTimeStamp> replayStartTimeRevision;
    if (auto node = reply.findPath("ietf-subscribed-notifications:replay-start-time-revision", libyang::InputOutputNodes::Output)) {
        replayStartTimeRevision = libyang::fromYangTimeFormat<sysrepo::NotificationTimeStamp::clock>(node->asTerm().valueStr());
    }

    return {
        std::get<uint32_t>(idNode->asTerm().value()),
        url,
        replayStartTimeRevision
    };
}

