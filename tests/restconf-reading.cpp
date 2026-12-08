/*
 * Copyright (C) 2023 CESNET, https://photonics.cesnet.cz/
 *
 * Written by Tomáš Pecka <tomas.pecka@cesnet.cz>
 * Written by Jan Kundrát <jan.kundrat@cesnet.cz>
 *
 */

#include <nghttp2/asio_http2.h>
#include <spdlog/spdlog.h>
#include <sysrepo-cpp/utils/utils.hpp>
#include "restconf/Server.h"
#include "tests/aux-utils.h"
#include "tests/configure.cmake.h"
#include "tests/event_watchers.h"
#include "tests/restconf-http-calls.h"

using namespace std::string_literals;

TEST_CASE("reading data")
{
    spdlog::set_level(spdlog::level::trace);
    sysrepo::setGlobalContextOptions(sysrepo::ContextFlags::LibYangPrivParsed | sysrepo::ContextFlags::NoPrinted, sysrepo::GlobalContextEffect::Immediate);
    auto srConn = sysrepo::Connection{};
    auto srSess = srConn.sessionStart(sysrepo::Datastore::Running);
    srSess.sendRPC(srSess.getContext().newPath("/ietf-factory-default:factory-reset"));
    auto nacmGuard = manageNacm(srSess);

    SUBSCRIBE_MODULE(sub1, srSess, "example");
    SUBSCRIBE_MODULE(sub2, srSess, "ietf-system");

    auto server = rousette::restconf::Server{srConn, SERVER_ADDRESS, SERVER_PORT};

    // something we can read
    srSess.switchDatastore(sysrepo::Datastore::Operational);
    srSess.setItem("/ietf-system:system/contact", "contact");
    srSess.setItem("/ietf-system:system/hostname", "hostname");
    srSess.setItem("/ietf-system:system/location", "location");
    srSess.setItem("/ietf-system:system/clock/timezone-utc-offset", "2");
    srSess.setItem("/ietf-system:system/radius/server[name='a']/udp/address", "1.1.1.1");
    srSess.setItem("/ietf-system:system/radius/server[name='a']/udp/shared-secret", "shared-secret");
    srSess.setItem("/example:config-nonconfig/nonconfig-node", "foo-config-false");
    srSess.applyChanges();

    srSess.switchDatastore(sysrepo::Datastore::Running);
    srSess.setItem("/example:top-level-leaf", "moo");
    srSess.setItem("/example:config-nonconfig/config-node", "foo-config-true");
    srSess.applyChanges();

    // setup real-like NACM
    setupRealNacm(srSess);

    DOCTEST_SUBCASE("API resource")
    {
        REQUIRE(get("/restconf/", {}) == Response{200, jsonHeaders, R"({
  "ietf-restconf:restconf": {
    "data": {},
    "operations": {},
    "yang-library-version": "2019-01-04"
  }
}
)"});
    }

    DOCTEST_SUBCASE("entire datastore")
    {
        // this relies on a NACM rule for anonymous access that filters out "a lot of stuff"
        REQUIRE(get(RESTCONF_DATA_ROOT, {}) == Response{200, jsonHeaders, R"({
  "example:top-level-leaf": "moo",
  "example:channel-plan": {},
  "example:tlc": {},
  "example:a": {
    "b": {
      "c": {}
    },
    "b1": {},
    "example-augment:b": {
      "c": {}
    }
  },
  "example:two-leafs": {},
  "example:config-nonconfig": {
    "config-node": "foo-config-true",
    "nonconfig-node": "foo-config-false"
  },
  "example:ordered-lists": {},
  "ietf-restconf-monitoring:restconf-state": {
    "capabilities": {
      "capability": [
        "urn:ietf:params:restconf:capability:defaults:1.0?basic-mode=explicit",
        "urn:ietf:params:restconf:capability:depth:1.0",
        "urn:ietf:params:restconf:capability:with-defaults:1.0",
        "urn:ietf:params:restconf:capability:filter:1.0",
        "urn:ietf:params:restconf:capability:fields:1.0"
      ]
    },
    "streams": {
      "stream": [
        {
          "name": "NETCONF",
          "description": "Default NETCONF notification stream",
          "access": [
            {
              "encoding": "xml"
            },
            {
              "encoding": "json"
            }
          ]
        }
      ]
    }
  },
  "ietf-subscribed-notifications:filters": {},
  "ietf-system:system": {
    "contact": "contact",
    "hostname": "hostname",
    "location": "location"
  }
}
)"});

        REQUIRE(head(RESTCONF_DATA_ROOT, {}) == Response{200, jsonHeaders, ""});

        REQUIRE(get(RESTCONF_ROOT_DS("operational"), {}) == Response{200, jsonHeaders, R"({
  "example:top-level-leaf": "moo",
  "example:channel-plan": {},
  "example:tlc": {},
  "example:a": {
    "b": {
      "c": {}
    },
    "b1": {},
    "example-augment:b": {
      "c": {}
    }
  },
  "example:two-leafs": {},
  "example:config-nonconfig": {
    "config-node": "foo-config-true",
    "nonconfig-node": "foo-config-false"
  },
  "example:ordered-lists": {},
  "ietf-restconf-monitoring:restconf-state": {
    "capabilities": {
      "capability": [
        "urn:ietf:params:restconf:capability:defaults:1.0?basic-mode=explicit",
        "urn:ietf:params:restconf:capability:depth:1.0",
        "urn:ietf:params:restconf:capability:with-defaults:1.0",
        "urn:ietf:params:restconf:capability:filter:1.0",
        "urn:ietf:params:restconf:capability:fields:1.0"
      ]
    },
    "streams": {
      "stream": [
        {
          "name": "NETCONF",
          "description": "Default NETCONF notification stream",
          "access": [
            {
              "encoding": "xml"
            },
            {
              "encoding": "json"
            }
          ]
        }
      ]
    }
  },
  "ietf-subscribed-notifications:filters": {},
  "ietf-system:system": {
    "contact": "contact",
    "hostname": "hostname",
    "location": "location"
  }
}
)"});

        REQUIRE(head(RESTCONF_ROOT_DS("operational"), {}) == Response{200, jsonHeaders, ""});

        REQUIRE(get(RESTCONF_ROOT_DS("running"), {}) == Response{200, jsonHeaders, R"({
  "example:top-level-leaf": "moo",
  "example:channel-plan": {},
  "example:tlc": {},
  "example:a": {
    "b": {
      "c": {}
    },
    "b1": {},
    "example-augment:b": {
      "c": {}
    }
  },
  "example:two-leafs": {},
  "example:config-nonconfig": {
    "config-node": "foo-config-true"
  },
  "example:ordered-lists": {},
  "ietf-subscribed-notifications:filters": {}
}
)"});
    }

    DOCTEST_SUBCASE("subtree")
    {
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system/clock", {AUTH_DWDM}) == Response{200, jsonHeaders, R"({
  "ietf-system:system": {
    "clock": {
      "timezone-utc-offset": 2
    }
  }
}
)"});
    }

    DOCTEST_SUBCASE("Basic querying of lists")
    {
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system/radius/server=a", {AUTH_DWDM}) == Response{200, jsonHeaders, R"({
  "ietf-system:system": {
    "radius": {
      "server": [
        {
          "name": "a",
          "udp": {
            "address": "1.1.1.1",
            "shared-secret": "shared-secret"
          }
        }
      ]
    }
  }
}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system/radius/server=a/udp/address", {AUTH_DWDM}) == Response{200, jsonHeaders, R"({
  "ietf-system:system": {
    "radius": {
      "server": [
        {
          "name": "a",
          "udp": {
            "address": "1.1.1.1"
          }
        }
      ]
    }
  }
}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system/radius?depth=1", {AUTH_DWDM}) == Response{200, jsonHeaders, R"({
  "ietf-system:system": {
    "radius": {}
  }
}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system/radius?depth=2", {AUTH_DWDM}) == Response{200, jsonHeaders, R"({
  "ietf-system:system": {
    "radius": {
      "server": [
        {
          "name": "a"
        }
      ],
      "options": {}
    }
  }
}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system/radius?depth=1&depth=1", {AUTH_DWDM}) == Response{400, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "protocol",
        "error-tag": "invalid-value",
        "error-message": "Query parameter 'depth' already specified"
      }
    ]
  }
}
)"});
        REQUIRE(head(RESTCONF_DATA_ROOT "/ietf-system:system/radius?depth=1&depth=1", {AUTH_DWDM}) == Response{400, jsonHeaders, ""});

        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system/radius?depth=unbounded", {AUTH_DWDM}) == Response{200, jsonHeaders, R"({
  "ietf-system:system": {
    "radius": {
      "server": [
        {
          "name": "a",
          "udp": {
            "address": "1.1.1.1",
            "shared-secret": "shared-secret"
          }
        }
      ],
      "options": {}
    }
  }
}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system/radius/server=b", {AUTH_DWDM}) == Response{404, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "invalid-value",
        "error-message": "No data from sysrepo."
      }
    ]
  }
}
)"});

        // percent-encoded comma is a part of the key value, it is not a delimiter
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system/radius/server=a%2Cb", {AUTH_DWDM}) == Response{404, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "invalid-value",
        "error-message": "No data from sysrepo."
      }
    ]
  }
}
)"});

        // comma is a delimiter of list key values
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system/radius/server=a,b", {AUTH_DWDM}) == Response{400, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "operation-failed",
        "error-message": "List '/ietf-system:system/radius/server' requires 1 keys"
      }
    ]
  }
}
)"});

        srSess.setItem("/example:list-with-union-keys[type='example:derived-identity'][name='name']", std::nullopt);
        srSess.setItem("/example:list-with-union-keys[type='example-types:another-derived-identity'][name='name']", std::nullopt);
        srSess.setItem("/example:list-with-union-keys[type='fiii'][name='name']", std::nullopt);
        srSess.setItem("/example:list-with-union-keys[type='zero'][name='name']", std::nullopt); // enum value
        srSess.setItem("/example:tlc/decimal-list[.='1.00']", std::nullopt);
        srSess.applyChanges();

        // dealing with keys which can have prefixes (YANG identities)
        REQUIRE(get(RESTCONF_DATA_ROOT "/example:list-with-union-keys=derived-identity,name", {AUTH_ROOT}) == Response{200, jsonHeaders, R"({
  "example:list-with-union-keys": [
    {
      "type": "derived-identity",
      "name": "name"
    }
  ]
}
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/example:list-with-union-keys=example%3Aderived-identity,name", {AUTH_ROOT}) == Response{200, jsonHeaders, R"({
  "example:list-with-union-keys": [
    {
      "type": "derived-identity",
      "name": "name"
    }
  ]
}
)"});

        // an identity from another module must be namespace-qualified
        REQUIRE(get(RESTCONF_DATA_ROOT "/example:list-with-union-keys=another-derived-identity,name", {AUTH_ROOT}) == Response{404, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "invalid-value",
        "error-message": "No data from sysrepo."
      }
    ]
  }
}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "/example:list-with-union-keys=example-types%3Aanother-derived-identity,name", {AUTH_ROOT}) == Response{200, jsonHeaders, R"({
  "example:list-with-union-keys": [
    {
      "type": "example-types:another-derived-identity",
      "name": "name"
    }
  ]
}
)"});

        // test canonicalization of list key values; the key value was inserted as "1.00"
        REQUIRE(get(RESTCONF_DATA_ROOT "/example:tlc/decimal-list=1", {AUTH_ROOT}) == Response{200, jsonHeaders, R"({
  "example:tlc": {
    "decimal-list": [
      "1.0"
    ]
  }
}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "/example:list-with-union-keys=zero,name", {AUTH_ROOT}) == Response{200, jsonHeaders, R"({
  "example:list-with-union-keys": [
    {
      "type": "zero",
      "name": "name"
    }
  ]
}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "/example:list-with-union-keys=example%3Azero,name", {AUTH_ROOT}) == Response{404, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "invalid-value",
        "error-message": "No data from sysrepo."
      }
    ]
  }
}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "/example:list-with-union-keys=fiii,name", {AUTH_ROOT}) == Response{200, jsonHeaders, R"({
  "example:list-with-union-keys": [
    {
      "type": "fiii",
      "name": "name"
    }
  ]
}
)"});
    }

    DOCTEST_SUBCASE("RPCs")
    {
        // empty allow header because the rpc is requested using /restconf/data and not /restconf/operations prefix
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system-restart", {AUTH_DWDM}) == Response{405,
                Response::Headers{ACCESS_CONTROL_ALLOW_ORIGIN, CONTENT_TYPE_JSON, {"allow", ""}}, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "protocol",
        "error-tag": "operation-not-supported",
        "error-message": "'/ietf-system:system-restart' is an RPC/Action node"
      }
    ]
  }
}
)"});
        // empty allow header because the rpc is requested using /restconf/data and not /restconf/operations prefix
        REQUIRE(head(RESTCONF_DATA_ROOT "/ietf-system:system-restart", {AUTH_DWDM}) == Response{405,
                Response::Headers{ACCESS_CONTROL_ALLOW_ORIGIN, CONTENT_TYPE_JSON, {"allow", ""}}, ""});

        REQUIRE(get(RESTCONF_DATA_ROOT "/example:tlc/list=eth0/example-action", {AUTH_DWDM}) == Response{405,
                Response::Headers{ACCESS_CONTROL_ALLOW_ORIGIN, CONTENT_TYPE_JSON, {"allow", "OPTIONS, POST"}}, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "protocol",
        "error-tag": "operation-not-supported",
        "error-message": "'/example:tlc/list/example-action' is an RPC/Action node"
      }
    ]
  }
}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "/example:tlc/list=eth0/example-action/i", {AUTH_DWDM}) == Response{400, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "operation-failed",
        "error-message": "'/example:tlc/list/example-action' is an RPC/Action node, any child of it can't be requested"
      }
    ]
  }
}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "/example:tlc/list=eth0/example-action/o", {AUTH_DWDM}) == Response{400, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "operation-failed",
        "error-message": "'/example:tlc/list/example-action' is an RPC/Action node, any child of it can't be requested"
      }
    ]
  }
}
)"});
    }

    DOCTEST_SUBCASE("Test data formats preference")
    {
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {}) == Response{200, jsonHeaders, R"({
  "ietf-system:system": {
    "contact": "contact",
    "hostname": "hostname",
    "location": "location"
  }
}
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"accept", "text/plain"}}) == Response{406, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "operation-not-supported",
        "error-message": "No requested format supported"
      }
    ]
  }
}
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"accept", "application/yang-data"}}) == Response{406, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "operation-not-supported",
        "error-message": "No requested format supported"
      }
    ]
  }
}
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"content-type", "text/plain"}}) == Response{415, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "operation-not-supported",
        "error-message": "content-type format value not supported"
      }
    ]
  }
}
)"});
        REQUIRE(head(RESTCONF_DATA_ROOT "/ietf-system:system", {{"content-type", "text/plain"}}) == Response{415, jsonHeaders, ""});
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"accept", "application/yang-data+json"}}) == Response{200, jsonHeaders, R"({
  "ietf-system:system": {
    "contact": "contact",
    "hostname": "hostname",
    "location": "location"
  }
}
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"content-type", "application/yang-data+json"}}) == Response{200, jsonHeaders, R"({
  "ietf-system:system": {
    "contact": "contact",
    "hostname": "hostname",
    "location": "location"
  }
}
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"content-type", "application/yang-data+jsonx"}}) == Response{415, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "operation-not-supported",
        "error-message": "content-type format value not supported"
      }
    ]
  }
}
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"content-type", "application/yang-data+xmlx"}}) == Response{415, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "operation-not-supported",
        "error-message": "content-type format value not supported"
      }
    ]
  }
}
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"content-type", "application/yang-data+json;charset=utf8"}}) == Response{200, jsonHeaders, R"({
  "ietf-system:system": {
    "contact": "contact",
    "hostname": "hostname",
    "location": "location"
  }
}
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"content-type", "application/yang-data+xml;q=0"}}) == Response{200, xmlHeaders, R"(<system xmlns="urn:ietf:params:xml:ns:yang:ietf-system">
  <contact>contact</contact>
  <hostname>hostname</hostname>
  <location>location</location>
</system>
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"accept", "application/yang-data+xml"}}) == Response{200, xmlHeaders, R"(<system xmlns="urn:ietf:params:xml:ns:yang:ietf-system">
  <contact>contact</contact>
  <hostname>hostname</hostname>
  <location>location</location>
</system>
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"accept", "application/yang-data+xml,application/yang-data+json"}}) == Response{200, xmlHeaders, R"(<system xmlns="urn:ietf:params:xml:ns:yang:ietf-system">
  <contact>contact</contact>
  <hostname>hostname</hostname>
  <location>location</location>
</system>
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"content-type", "application/yang-data+xml"}, {"accept", "application/yang-data+json"}}) == Response{200, jsonHeaders, R"({
  "ietf-system:system": {
    "contact": "contact",
    "hostname": "hostname",
    "location": "location"
  }
}
)"});
        for (const std::string accept : {"blabla", "application/yang-data+json;q=0"}) {
            CAPTURE(accept);
            REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"accept", accept}}) == Response{406, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "operation-not-supported",
        "error-message": "No requested format supported"
      }
    ]
  }
}
)"});
        }
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"accept", "*/*"}}) == Response{200, jsonHeaders, R"({
  "ietf-system:system": {
    "contact": "contact",
    "hostname": "hostname",
    "location": "location"
  }
}
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"accept", "application/*"}}) == Response{200, jsonHeaders, R"({
  "ietf-system:system": {
    "contact": "contact",
    "hostname": "hostname",
    "location": "location"
  }
}
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"accept", "image/*"}}) == Response{406, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "operation-not-supported",
        "error-message": "No requested format supported"
      }
    ]
  }
}
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"content-type", "application/*"}}) == Response{415, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "operation-not-supported",
        "error-message": "content-type format value not supported"
      }
    ]
  }
}
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"accept", "application/yang-data+json;q=0.4,application/yang-data+xml"}}) == Response{200, xmlHeaders, R"(<system xmlns="urn:ietf:params:xml:ns:yang:ietf-system">
  <contact>contact</contact>
  <hostname>hostname</hostname>
  <location>location</location>
</system>
)"});

        // case insensitivity of MIME types
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {{"accept", "APPlication/YANG-DATA+json;q=0.4,application/yang-data+XML"}}) == Response{200, xmlHeaders, R"(<system xmlns="urn:ietf:params:xml:ns:yang:ietf-system">
  <contact>contact</contact>
  <hostname>hostname</hostname>
  <location>location</location>
</system>
)"});
    }

    SECTION("NMDA (RFC 8527)")
    {
        srSess.switchDatastore(sysrepo::Datastore::Startup);
        srSess.setItem("/ietf-system:system/contact", "startup-contact");
        srSess.applyChanges();

        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-system:system", {}) == Response{200, jsonHeaders, R"({
  "ietf-system:system": {
    "contact": "contact",
    "hostname": "hostname",
    "location": "location"
  }
}
)"});

        REQUIRE(get(RESTCONF_ROOT_DS("startup") "/ietf-system:system", {}) == Response{200, jsonHeaders, R"({
  "ietf-system:system": {
    "contact": "startup-contact"
  }
}
)"});
    }

    SECTION("yang-library-version")
    {
        REQUIRE(get(RESTCONF_ROOT "/yang-library-version", {}) == Response{200, jsonHeaders, R"({
  "ietf-restconf:yang-library-version": "2019-01-04"
}
)"});

        REQUIRE(get(RESTCONF_ROOT "/yang-library-version", {{"accept", "application/yang-data+xml"}}) == Response{200, xmlHeaders,
                R"(<yang-library-version xmlns="urn:ietf:params:xml:ns:yang:ietf-restconf">2019-01-04</yang-library-version>
)"});

        REQUIRE(head(RESTCONF_ROOT "/yang-library-version", {}) == Response{200, jsonHeaders, ""});
        REQUIRE(head(RESTCONF_ROOT "/yang-library-version", {{"accept", "application/yang-data+xml"}}) == Response{200, xmlHeaders, ""});
    }

    SECTION("restconf monitoring")
    {
        // with forwarded header we can report full stream location
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-restconf-monitoring:restconf-state", {FORWARDED}) == Response{200, jsonHeaders, R"({
  "ietf-restconf-monitoring:restconf-state": {
    "capabilities": {
      "capability": [
        "urn:ietf:params:restconf:capability:defaults:1.0?basic-mode=explicit",
        "urn:ietf:params:restconf:capability:depth:1.0",
        "urn:ietf:params:restconf:capability:with-defaults:1.0",
        "urn:ietf:params:restconf:capability:filter:1.0",
        "urn:ietf:params:restconf:capability:fields:1.0"
      ]
    },
    "streams": {
      "stream": [
        {
          "name": "NETCONF",
          "description": "Default NETCONF notification stream",
          "access": [
            {
              "encoding": "xml",
              "location": "http://example.net/streams/NETCONF/XML"
            },
            {
              "encoding": "json",
              "location": "http://example.net/streams/NETCONF/JSON"
            }
          ]
        }
      ]
    }
  }
}
)"});

    }

    SECTION("with-defaults")
    {
        SECTION("Implicit default node")
        {

            REQUIRE(get(RESTCONF_DATA_ROOT "/example:a?with-defaults=report-all", {}) == Response{200, jsonHeaders, R"({
  "example:a": {
    "b": {
      "c": {
        "enabled": true
      }
    },
    "b1": {},
    "example-augment:b": {
      "c": {
        "enabled": true
      }
    }
  }
}
)"});
            REQUIRE(get(RESTCONF_DATA_ROOT "/example:a?with-defaults=explicit", {}) == Response{200, jsonHeaders, R"({
  "example:a": {
    "b": {
      "c": {}
    },
    "b1": {},
    "example-augment:b": {
      "c": {}
    }
  }
}
)"});
            // FIXME: libyang is not really consistent in printing of NP-containers when trimming away the defaults...
            REQUIRE(get(RESTCONF_DATA_ROOT "/example:a?with-defaults=trim", {}) == Response{200, jsonHeaders, R"({

}
)"});
            // libyang prints nothing at all in XML
            REQUIRE(get(RESTCONF_DATA_ROOT "/example:a?with-defaults=trim", {{"accept", "application/yang-data+xml"}}) == Response{200, xmlHeaders, ""});
            REQUIRE(get(RESTCONF_DATA_ROOT "/example:a?with-defaults=report-all-tagged", {}) == Response{200, jsonHeaders, R"({
  "example:a": {
    "b": {
      "c": {
        "enabled": true,
        "@enabled": {
          "ietf-netconf-with-defaults:default": true
        }
      }
    },
    "b1": {},
    "example-augment:b": {
      "c": {
        "enabled": true,
        "@enabled": {
          "ietf-netconf-with-defaults:default": true
        }
      }
    }
  }
}
)"});
        }

        SECTION("Explicit default node")
        {
            srSess.switchDatastore(sysrepo::Datastore::Running);
            srSess.setItem("/example:a/b/c/enabled", "true");
            srSess.applyChanges();

            REQUIRE(get(RESTCONF_DATA_ROOT "/example:a?with-defaults=report-all", {}) == Response{200, jsonHeaders, R"({
  "example:a": {
    "b": {
      "c": {
        "enabled": true
      }
    },
    "b1": {},
    "example-augment:b": {
      "c": {
        "enabled": true
      }
    }
  }
}
)"});

            REQUIRE(get(RESTCONF_DATA_ROOT "/example:a?with-defaults=explicit", {}) == Response{200, jsonHeaders, R"({
  "example:a": {
    "b": {
      "c": {
        "enabled": true
      }
    },
    "b1": {},
    "example-augment:b": {
      "c": {}
    }
  }
}
)"});

            // FIXME: libyang is not consistent here:
            // - /example:a/b/c NP-container *is* printed,
            // - /example:a/example-augment:b/c NP-container is *not* printed
            REQUIRE(get(RESTCONF_DATA_ROOT "/example:a?with-defaults=trim", {}) == Response{200, jsonHeaders, R"({
  "example:a": {
    "b": {
      "c": {}
    }
  }
}
)"});

            REQUIRE(get(RESTCONF_DATA_ROOT "/example:a?with-defaults=report-all-tagged", {}) == Response{200, jsonHeaders, R"({
  "example:a": {
    "b": {
      "c": {
        "enabled": true,
        "@enabled": {
          "ietf-netconf-with-defaults:default": true
        }
      }
    },
    "b1": {},
    "example-augment:b": {
      "c": {
        "enabled": true,
        "@enabled": {
          "ietf-netconf-with-defaults:default": true
        }
      }
    }
  }
}
)"});
        }
    }

    SECTION("Implicit node with default value")
    {
        // RFC 8040, 3.5.4: If target of the query is implicitly created node with default value, ignore basic mode
        REQUIRE(get(RESTCONF_DATA_ROOT "/example:a/b/c/enabled", {}) == Response{200, jsonHeaders, R"({
  "example:a": {
    "b": {
      "c": {
        "enabled": true
      }
    }
  }
}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "/example:a/b/c/enabled?with-defaults=explicit", {}) == Response{200, jsonHeaders, R"({
  "example:a": {
    "b": {
      "c": {}
    }
  }
}
)"});

        // again, libyang is not 100% consistent in the `trim` mode
        REQUIRE(get(RESTCONF_DATA_ROOT "/example:a/b/c/enabled?with-defaults=trim", {}) == Response{200, jsonHeaders, R"({

}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "/example:a/b/c/enabled?with-defaults=report-all", {}) == Response{200, jsonHeaders, R"({
  "example:a": {
    "b": {
      "c": {
        "enabled": true
      }
    }
  }
}
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/example:a/b/c/enabled?with-defaults=report-all-tagged", {}) == Response{200, jsonHeaders, R"({
  "example:a": {
    "b": {
      "c": {
        "enabled": true,
        "@enabled": {
          "ietf-netconf-with-defaults:default": true
        }
      }
    }
  }
}
)"});
    }

    SECTION("content query param")
    {
        REQUIRE(get(RESTCONF_DATA_ROOT "/example:config-nonconfig", {}) == Response{200, jsonHeaders, R"({
  "example:config-nonconfig": {
    "config-node": "foo-config-true",
    "nonconfig-node": "foo-config-false"
  }
}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "/example:config-nonconfig?content=config", {}) == Response{200, jsonHeaders, R"({
  "example:config-nonconfig": {
    "config-node": "foo-config-true"
  }
}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "/example:config-nonconfig?content=nonconfig", {}) == Response{200, jsonHeaders, R"({
  "example:config-nonconfig": {
    "nonconfig-node": "foo-config-false"
  }
}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "/example:config-nonconfig?content=all", {}) == Response{200, jsonHeaders, R"({
  "example:config-nonconfig": {
    "config-node": "foo-config-true",
    "nonconfig-node": "foo-config-false"
  }
}
)"});
    }

    SECTION("fields filtering")
    {
        srSess.switchDatastore(sysrepo::Datastore::Running);
        srSess.setItem("/example:tlc/list[name='blabla']/choice1", "c1");
        srSess.setItem("/example:tlc/list[name='blabla']/collection[.='42']", std::nullopt);
        srSess.setItem("/example:tlc/list[name='blabla']/nested[first='1'][second='2'][third='3']/fourth", "4");
        srSess.setItem("/example:tlc/list[name='blabla']/nested[first='1'][second='2'][third='3']/data/a", "a");
        srSess.setItem("/example:tlc/list[name='blabla']/nested[first='1'][second='2'][third='3']/data/other-data/b", "b");
        srSess.setItem("/example:tlc/list[name='blabla']/nested[first='1'][second='2'][third='3']/data/other-data/c", "c");
        srSess.applyChanges();

        REQUIRE(get(RESTCONF_DATA_ROOT "/example:tlc/list=blabla?fields=choice1;collection", {}) == Response{200, jsonHeaders, R"({
  "example:tlc": {
    "list": [
      {
        "name": "blabla",
        "collection": [
          42
        ],
        "choice1": "c1"
      }
    ]
  }
}
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/example:tlc/list=blabla?fields=choice1;choice2;nested/data(a;other-data/b)", {}) == Response{200, jsonHeaders, R"({
  "example:tlc": {
    "list": [
      {
        "name": "blabla",
        "nested": [
          {
            "first": "1",
            "second": 2,
            "third": "3",
            "data": {
              "a": "a",
              "other-data": {
                "b": "b"
              }
            }
          }
        ],
        "choice1": "c1"
      }
    ]
  }
}
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/example:tlc/list=blabla?fields=hehe", {}) == Response{400, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "operation-failed",
        "error-message": "Can't find schema node for '/example:tlc/list[name='blabla']/hehe'"
      }
    ]
  }
}
)"});
        REQUIRE(get(RESTCONF_DATA_ROOT "/example:tlc/list=blabla?fields=nested/data&depth=1", {}) == Response{200, jsonHeaders, R"({
  "example:tlc": {
    "list": [
      {
        "name": "blabla",
        "nested": [
          {
            "first": "1",
            "second": 2,
            "third": "3",
            "data": {}
          }
        ]
      }
    ]
  }
}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "/example:tlc/list=blabla?fields=nested/data&depth=2", {}) == Response{200, jsonHeaders, R"({
  "example:tlc": {
    "list": [
      {
        "name": "blabla",
        "nested": [
          {
            "first": "1",
            "second": 2,
            "third": "3",
            "data": {
              "a": "a",
              "other-data": {}
            }
          }
        ]
      }
    ]
  }
}
)"});

        // whole datastore with fields filtering
        REQUIRE(get(RESTCONF_DATA_ROOT "?fields=example:tlc/list/nested/data&depth=1", {}) == Response{200, jsonHeaders, R"({
  "example:tlc": {
    "list": [
      {
        "name": "blabla",
        "nested": [
          {
            "first": "1",
            "second": 2,
            "third": "3",
            "data": {}
          }
        ]
      }
    ]
  }
}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "?fields=example:tlc/list/nested/data&depth=2", {}) == Response{200, jsonHeaders, R"({
  "example:tlc": {
    "list": [
      {
        "name": "blabla",
        "nested": [
          {
            "first": "1",
            "second": 2,
            "third": "3",
            "data": {
              "a": "a",
              "other-data": {}
            }
          }
        ]
      }
    ]
  }
}
)"});

        // nonexistent schema node in fields: missing prefix in tlc because we query root node so libyang can't infer the prefix from the path
        REQUIRE(get(RESTCONF_DATA_ROOT "?fields=tlc", {}) == Response{400, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "operation-failed",
        "error-message": "Can't find schema node for '/tlc'"
      }
    ]
  }
}
)"});

        // nonexistent schema node in fields
        REQUIRE(get(RESTCONF_DATA_ROOT "?fields=example:tlc/ob-la-di-ob-la-da", {}) == Response{400, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "operation-failed",
        "error-message": "Can't find schema node for '/example:tlc/ob-la-di-ob-la-da'"
      }
    ]
  }
}
)"});
    }

    SECTION("OPTIONS method")
    {
        // RPC node
        REQUIRE(options(RESTCONF_OPER_ROOT "/example:test-rpc", {}) == Response{200, Response::Headers{ACCESS_CONTROL_ALLOW_ORIGIN, {"allow", "OPTIONS, POST"}}, ""});

        // data resource
        REQUIRE(options(RESTCONF_DATA_ROOT "/example:tlc/list=a", {}) == Response{200,
                Response::Headers{ACCESS_CONTROL_ALLOW_ORIGIN, {"allow", "DELETE, GET, HEAD, OPTIONS, PATCH, POST, PUT"}, ACCEPT_PATCH}, ""});

        // percent-encoded keys are decoded only once
        REQUIRE(options(RESTCONF_DATA_ROOT "/example:tlc/list=a%2Fb", {}) == Response{200,
                Response::Headers{ACCESS_CONTROL_ALLOW_ORIGIN, {"allow", "DELETE, GET, HEAD, OPTIONS, PATCH, POST, PUT"}, ACCEPT_PATCH}, ""});
        REQUIRE(options(RESTCONF_DATA_ROOT "/example:tlc/list=a%25b", {}) == Response{200,
                Response::Headers{ACCESS_CONTROL_ALLOW_ORIGIN, {"allow", "DELETE, GET, HEAD, OPTIONS, PATCH, POST, PUT"}, ACCEPT_PATCH}, ""});

        // ds root
        REQUIRE(options(RESTCONF_DATA_ROOT, {}) == Response{200,
                Response::Headers{ACCESS_CONTROL_ALLOW_ORIGIN, {"allow", "GET, HEAD, OPTIONS, PATCH, POST, PUT"}, ACCEPT_PATCH}, ""});
        REQUIRE(options(RESTCONF_ROOT_DS("operational"), {}) == Response{200,
                Response::Headers{ACCESS_CONTROL_ALLOW_ORIGIN, {"allow", "GET, HEAD, OPTIONS, PATCH, POST, PUT"}, ACCEPT_PATCH}, ""});

        REQUIRE(options(RESTCONF_DATA_ROOT "/example:tlc/list", {}) == Response{400, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "operation-failed",
        "error-message": "List '/example:tlc/list' requires 1 keys"
      }
    ]
  }
}
)"});
        REQUIRE(options(RESTCONF_OPER_ROOT "/example:test-rpc/i", {}) == Response{400, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "operation-failed",
        "error-message": "'/example:test-rpc' is an RPC/Action node, any child of it can't be requested"
      }
    ]
  }
}
)"});
    }

    SECTION(".well-known")
    {
        auto resp = get("/.well-known/host-meta", {});
        REQUIRE(resp.statusCode == 200);
        REQUIRE(resp.headers.count("content-type") == 1);
        REQUIRE(resp.headers.find("content-type")->second.value == "application/xrd+xml");
        auto blob = resp.data;

        // The following abomination is a desperate developer's attempt at parsing non-YANG XML without bringing in
        // an libxml2 dependency to a project -- just to test for one fraking character. Behold, this ain't pretty.
        auto wrapped = R"(<errors xmlns="urn:ietf:params:xml:ns:yang:ietf-restconf">
        <error>
          <error-type>protocol</error-type>
          <error-tag>bleh</error-tag>
          <error-info>)"s
        + blob
        + R"(</error-info>
        </error>
        </errors>)";

        auto ctx = libyang::Context{libyang::internalModuleDirectory(),
                                    libyang::ContextOptions::NoYangLibrary | libyang::ContextOptions::DisableSearchCwd};
        ctx.setSearchDir(std::filesystem::path{CMAKE_CURRENT_SOURCE_DIR} / "yang");
        ctx.loadModule("ietf-restconf");
        auto root = ctx.parseData(wrapped, libyang::DataFormat::XML);
        REQUIRE(!!root);
        const auto payload = root->findXPath("/ietf-restconf:errors/error/error-info");
        REQUIRE(payload.size() == 1);
        auto any = payload.front().asAny();
        REQUIRE(!!any.node());
        const auto xrd = *any.node();
        REQUIRE(xrd.isOpaque());
        REQUIRE(xrd.asOpaque().name().name == "XRD");
        REQUIRE(xrd.asOpaque().name().moduleOrNamespace == "http://docs.oasis-open.org/ns/xri/xrd-1.0");
        const auto children = xrd.immediateChildren();
        REQUIRE(std::distance(children.begin(), children.end()) == 1);
        REQUIRE(children.begin()->isOpaque());
        REQUIRE(children.begin()->asOpaque().name().name == "Link");
        const auto attrs = children.begin()->asOpaque().attributes();
        REQUIRE(std::distance(attrs.begin(), attrs.end()) == 2);
        auto it = attrs.begin();
        REQUIRE(!it->name().moduleOrNamespace);
        REQUIRE(!it->name().prefix);
        REQUIRE(it->name().name == "rel");
        REQUIRE(it->valueStr() == "restconf");
        ++it;
        REQUIRE(!it->name().moduleOrNamespace);
        REQUIRE(!it->name().prefix);
        REQUIRE(it->name().name == "href");
        REQUIRE(it->valueStr() == "/restconf/");
    }

    DOCTEST_SUBCASE("URI syntax errors propagate as error-info")
    {
        REQUIRE(get("/restconf/bla:bla", {}) == Response{400, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "protocol",
        "error-tag": "invalid-value",
        "error-message": "Syntax error in URI (path) at position 10: expected RESTCONF resource",
        "error-info": {
          "rousette:uri-error": {
            "offset": 10,
            "expected-token": "RESTCONF resource"
          }
        }
      }
    ]
  }
}
)"});

        REQUIRE(get(RESTCONF_DATA_ROOT "/example:tlc/list=blabla?fields=;", {CONTENT_TYPE_XML}) == Response{400, xmlHeaders, R"(<errors xmlns="urn:ietf:params:xml:ns:yang:ietf-restconf">
  <error>
    <error-type>protocol</error-type>
    <error-tag>invalid-value</error-tag>
    <error-message>Syntax error in URI (query) at position 46: expected identifier</error-message>
    <error-info>
      <uri-error xmlns="urn:cesnet:params:xml:ns:yang:czechlight:rousette">
        <offset>46</offset>
        <expected-token>identifier</expected-token>
      </uri-error>
    </error-info>
  </error>
</errors>
)"});
    }
}
