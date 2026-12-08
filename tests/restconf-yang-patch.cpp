/*
 * Copyright (C) 2024 CESNET, https://photonics.cesnet.cz/
 *
 * Written by Tomáš Pecka <tomas.pecka@cesnet.cz>
 *
 */

#include <nghttp2/asio_http2.h>
#include <spdlog/spdlog.h>
#include <sysrepo-cpp/utils/utils.hpp>
#include "restconf/Server.h"
#include "tests/aux-utils.h"
#include "tests/event_watchers.h"
#include "tests/restconf-http-calls.h"
#include "tests/pretty_printers.h"

TEST_CASE("YANG patch")
{
    spdlog::set_level(spdlog::level::trace);
    sysrepo::setGlobalContextOptions(sysrepo::ContextFlags::LibYangPrivParsed | sysrepo::ContextFlags::NoPrinted, sysrepo::GlobalContextEffect::Immediate);
    auto srConn = sysrepo::Connection{};
    auto srSess = srConn.sessionStart(sysrepo::Datastore::Running);
    auto nacmGuard = manageNacm(srSess);
    auto server = rousette::restconf::Server{srConn, SERVER_ADDRESS, SERVER_PORT};

    trompeloeil::sequence seq1;

    srSess.sendRPC(srSess.getContext().newPath("/ietf-factory-default:factory-reset"));

    setupRealNacm(srSess);

    DatastoreChangesMock dsChangesMock;
    auto changesExample = datastoreChangesSubscription(srSess, dsChangesMock, "example");

    // basic inputs

    EXPECT_CHANGE(CREATED("/example:top-level-leaf", "sorry"));
    REQUIRE(patch(RESTCONF_DATA_ROOT, {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "comment" : "This thing can have comments, right?",
    "edit" : [
      {
        "edit-id" : "edit",
        "operation" : "create",
        "target" : "/example:top-level-leaf",
        "value" : {
          "example:top-level-leaf" : "sorry"
        }
      }
    ]
  }
})") == Response{200, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "ok": [null]
  }
}
)"});

    EXPECT_CHANGE(MODIFIED("/example:top-level-leaf", "sorry not sorry"));
    REQUIRE(patch(RESTCONF_DATA_ROOT, {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_XML}, R"(
<yang-patch xmlns="urn:ietf:params:xml:ns:yang:ietf-yang-patch">
  <patch-id>patch</patch-id>
  <edit>
    <edit-id>edit</edit-id>
    <operation>replace</operation>
    <target>/example:top-level-leaf</target>
    <value xmlns:example="http://example.tld/example">
      <example:top-level-leaf>sorry not sorry</example:top-level-leaf>
    </value>
  </edit>
</yang-patch>
)") == Response{200, xmlHeaders, R"(<yang-patch-status xmlns="urn:ietf:params:xml:ns:yang:ietf-yang-patch">
  <patch-id>patch</patch-id>
  <ok/>
</yang-patch-status>
)"});

    // media type is case-insensitive and can have parameters
    for (const std::string contentType : {"Application/YANG-Patch+JSON", "application/yang-patch+json; charset=utf-8"}) {
        CAPTURE(contentType);
        EXPECT_CHANGE(MODIFIED("/example:top-level-leaf", contentType));
        REQUIRE(patch(RESTCONF_DATA_ROOT, {AUTH_ROOT, {"content-type", contentType}}, std::string{R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "edit",
        "operation" : "replace",
        "target" : "/example:top-level-leaf",
        "value" : {
          "example:top-level-leaf" : ")"} + contentType + R"("
        }
      }
    ]
  }
})") == Response{200, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "ok": [null]
  }
}
)"});
    }

    // YANG patch is only for PATCH
    {
        const auto yangPatchOnlyWithPatch = Response{415, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "operation-not-supported",
        "error-message": "YANG patch is supported only with the PATCH method."
      }
    ]
  }
}
)"};
        const auto body = R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "edit",
        "operation" : "replace",
        "target" : "/example:top-level-leaf",
        "value" : {
          "example:top-level-leaf" : "not applied"
        }
      }
    ]
  }
})";
        REQUIRE(put(RESTCONF_DATA_ROOT, {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, body) == yangPatchOnlyWithPatch);
        REQUIRE(post(RESTCONF_DATA_ROOT, {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, body) == yangPatchOnlyWithPatch);
        REQUIRE(post(RESTCONF_OPER_ROOT "/example:test-rpc", {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, body) == yangPatchOnlyWithPatch);
        REQUIRE(get(RESTCONF_DATA_ROOT "/example:top-level-leaf", {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}) == yangPatchOnlyWithPatch);

        // ...and the same body sent as plain data (yang-data+json) is not datastore content, it must not replace the datastore
        const auto notDatastoreData = Response{400, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "protocol",
        "error-tag": "unknown-element",
        "error-path": "/ietf-yang-patch:yang-patch",
        "error-message": "Node is not datastore data."
      }
    ]
  }
}
)"};
        REQUIRE(put(RESTCONF_DATA_ROOT, {AUTH_ROOT, CONTENT_TYPE_JSON}, body) == notDatastoreData);
        REQUIRE(patch(RESTCONF_DATA_ROOT, {AUTH_ROOT, CONTENT_TYPE_JSON}, body) == notDatastoreData);
        REQUIRE(post(RESTCONF_DATA_ROOT, {AUTH_ROOT, CONTENT_TYPE_JSON}, body) == notDatastoreData);

        // ...nor a data resource
        const auto notDataResource = Response{400, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "application",
        "error-tag": "operation-failed",
        "error-message": "'/ietf-yang-patch:yang-patch' is not a data resource"
      }
    ]
  }
}
)"};
        REQUIRE(get(RESTCONF_DATA_ROOT "/ietf-yang-patch:yang-patch", {AUTH_ROOT}) == notDataResource);
        REQUIRE(put(RESTCONF_DATA_ROOT "/ietf-yang-patch:yang-patch", {AUTH_ROOT, CONTENT_TYPE_JSON}, body) == notDataResource);
    }

    // Create multiple things
    EXPECT_CHANGE(
        MODIFIED("/example:top-level-leaf", "whatever"),
        CREATED("/example:two-leafs/a", "value-a"),
        CREATED("/example:two-leafs/b", "value-b"));
    REQUIRE(patch(RESTCONF_DATA_ROOT, {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "edit1",
        "operation" : "replace",
        "target" : "/example:top-level-leaf",
        "value" : {
          "example:top-level-leaf" : "whatever"
        }
      },
      {
        "edit-id" : "edit2",
        "operation" : "create",
        "target" : "/example:two-leafs",
        "value" : {
          "example:two-leafs" : {
            "a": "value-a",
            "b": "value-b",
          }
        }
      }
    ]
  }
})") == Response{200, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "ok": [null]
  }
}
)"});

    EXPECT_CHANGE(DELETED("/example:top-level-leaf", "whatever"));
    REQUIRE(patch(RESTCONF_DATA_ROOT, {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "edit",
        "operation" : "remove",
        "target" : "/example:top-level-leaf"
      }
    ]
  }
})") == Response{200, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "ok": [null]
  }
}
)"});

    EXPECT_CHANGE(
        MODIFIED("/example:two-leafs/a", "aaa"),
        MODIFIED("/example:two-leafs/b", "bbb"));
    REQUIRE(patch(RESTCONF_DATA_ROOT "/example:two-leafs", {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "edit",
        "operation" : "replace",
        "target" : "/example:a",
        "value" : {
          "example:a" : "aaa"
        }
      },
      {
        "edit-id" : "edit",
        "operation" : "replace",
        "target" : "/example:b",
        "value" : {
          "example:b" : "bbb"
        }
      }
    ]
  }
})") == Response{200, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "ok": [null]
  }
}
)"});

    // missing patch-id
    REQUIRE(patch(RESTCONF_DATA_ROOT "/example:tlc", {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({"ietf-yang-patch:yang-patch" : {}})") == Response{400, jsonHeaders, R"({
  "ietf-restconf:errors": {
    "error": [
      {
        "error-type": "protocol",
        "error-tag": "invalid-value",
        "error-message": "Expected data node 'patch-id' not found."
      }
    ]
  }
}
)"});

    // edits cancel each other
    REQUIRE(patch(RESTCONF_DATA_ROOT, {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "edit1",
        "operation" : "create",
        "target" : "/example:top-level-leaf",
        "value" : {
          "example:top-level-leaf" : "hi"
        }
      },
      {
        "edit-id" : "edit2",
        "operation" : "remove",
        "target" : "/example:top-level-leaf"
      }
    ]
  }
})") == Response{200, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "ok": [null]
  }
}
)"});

    // empty edit list
    REQUIRE(patch(RESTCONF_DATA_ROOT, {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : []
  }
})") == Response{200, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "ok": [null]
  }
}
)"});

    // missing namespace in the value node
    REQUIRE(patch(RESTCONF_DATA_ROOT, {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_XML}, R"(
<yang-patch xmlns="urn:ietf:params:xml:ns:yang:ietf-yang-patch">
  <patch-id>patch</patch-id>
  <edit>
    <edit-id>edit</edit-id>
    <operation>create</operation>
    <target>/example:top-level-leaf</target>
    <value>
      <example:top-level-leaf>sorry not sorry</example:top-level-leaf>
    </value>
  </edit>
</yang-patch>
)") == Response{400, xmlHeaders, R"(<yang-patch-status xmlns="urn:ietf:params:xml:ns:yang:ietf-yang-patch">
  <patch-id>patch</patch-id>
  <edit-status>
    <edit>
      <edit-id>edit</edit-id>
      <errors>
        <error>
          <error-type>protocol</error-type>
          <error-tag>invalid-value</error-tag>
          <error-message>Validation failure: Can't parse data: LY_EVALID</error-message>
        </error>
      </errors>
    </edit>
  </edit-status>
</yang-patch-status>
)"});

    // one invalid edit rejects the whole patch, no other edit is applied
    REQUIRE(patch(RESTCONF_DATA_ROOT, {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "edit1",
        "operation" : "merge",
        "target" : "/example:top-level-leaf",
        "value" : {
          "example:top-level-leaf" : "applied anyway"
        }
      },
      {
        "edit-id" : "edit2",
        "operation" : "merge",
        "target" : "/example:nonexistent",
        "value" : {
          "example:nonexistent" : "x"
        }
      },
      {
        "edit-id" : "edit3",
        "operation" : "create",
        "target" : "/example:top-level-list=edit3",
        "value" : {
          "example:top-level-list" : [{"name": "edit3"}]
        }
      }
    ]
  }
})") == Response{400, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "edit-status": {
      "edit": [
        {
          "edit-id": "edit2",
          "errors": {
            "error": [
              {
                "error-type": "protocol",
                "error-tag": "invalid-value",
                "error-message": "Validation failure: Can't parse data: LY_EVALID"
              }
            ]
          }
        }
      ]
    }
  }
}
)"});

    // quotes in edit-id
    REQUIRE(patch(RESTCONF_DATA_ROOT, {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "it's an edit",
        "operation" : "merge",
        "target" : "/example:nonexistent",
        "value" : {
          "example:nonexistent" : "x"
        }
      }
    ]
  }
})") == Response{400, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "edit-status": {
      "edit": [
        {
          "edit-id": "it's an edit",
          "errors": {
            "error": [
              {
                "error-type": "protocol",
                "error-tag": "invalid-value",
                "error-message": "Validation failure: Can't parse data: LY_EVALID"
              }
            ]
          }
        }
      ]
    }
  }
}
)"});

    // an edit-id with both kinds of quotes cannot be used in a path, so the error is reported for the whole patch
    REQUIRE(patch(RESTCONF_DATA_ROOT, {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "it's an \"edit\"",
        "operation" : "merge",
        "target" : "/example:nonexistent",
        "value" : {
          "example:nonexistent" : "x"
        }
      }
    ]
  }
})") == Response{400, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "errors": {
      "error": [
        {
          "error-type": "protocol",
          "error-tag": "invalid-value",
          "error-message": "Validation failure: Can't parse data: LY_EVALID"
        }
      ]
    }
  }
}
)"});

    // create list entries
    EXPECT_CHANGE(
        CREATED("/example:tlc/list[name='libyang']", std::nullopt),
        CREATED("/example:tlc/list[name='libyang']/name", "libyang"),
        CREATED("/example:tlc/list[name='libyang']/choice1", "libyang"),
        CREATED("/example:tlc/list[name='netopeer2']", std::nullopt),
        CREATED("/example:tlc/list[name='netopeer2']/name", "netopeer2"),
        CREATED("/example:tlc/list[name='netopeer2']/choice2", "netopeer2"));
    REQUIRE(patch(RESTCONF_DATA_ROOT "/example:tlc", {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "edit1",
        "operation" : "create",
        "target" : "/list=libyang",
        "value" : {
          "example:list" : [
            {
              "name" : "libyang",
              "choice1": "libyang"
            }
          ]
        }
      },
      {
        "edit-id" : "edit2",
        "operation" : "create",
        "target" : "/list=netopeer2",
        "value" : {
          "example:list" : [
            {
              "name" : "netopeer2",
              "choice2": "netopeer2"
            }
          ]
        }
      }
    ]
  }
})") == Response{200, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "ok": [null]
  }
}
)"});

    EXPECT_CHANGE(
        CREATED("/example:tlc/list[name='sysrepo']", std::nullopt),
        CREATED("/example:tlc/list[name='sysrepo']/name", "sysrepo"),
        CREATED("/example:tlc/list[name='sysrepo']/choice1", "sysrepo"));
    REQUIRE(patch(RESTCONF_DATA_ROOT, {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "edit1",
        "operation" : "create",
        "target" : "/example:tlc/list=sysrepo",
        "value" : {
          "example:list" : [
            {
              "name" : "sysrepo",
              "choice1": "sysrepo"
            }
          ]
        }
      }
    ]
  }
})") == Response{200, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "ok": [null]
  }
}
)"});

    // delete list entry
    EXPECT_CHANGE(
        DELETED("/example:tlc/list[name='sysrepo']", std::nullopt),
        DELETED("/example:tlc/list[name='sysrepo']/name", "sysrepo"),
        DELETED("/example:tlc/list[name='sysrepo']/choice1", "sysrepo"));
    REQUIRE(patch(RESTCONF_DATA_ROOT, {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "edit1",
        "operation" : "remove",
        "target" : "/example:tlc/list=sysrepo"
      }
    ]
  }
})") == Response{200, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "ok": [null]
  }
}
)"});

    // delete list entry
    EXPECT_CHANGE(
        DELETED("/example:tlc/list[name='netopeer2']", std::nullopt),
        DELETED("/example:tlc/list[name='netopeer2']/name", "netopeer2"),
        DELETED("/example:tlc/list[name='netopeer2']/choice2", "netopeer2"));
    REQUIRE(patch(RESTCONF_DATA_ROOT "/example:tlc", {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "edit1",
        "operation" : "remove",
        "target" : "/list=netopeer2"
      }
    ]
  }
})") == Response{200, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "ok": [null]
  }
}
)"});

    // modify list entry
    EXPECT_CHANGE(MODIFIED("/example:tlc/list[name='libyang']/choice1", "libyang-cpp"));
    REQUIRE(patch(RESTCONF_DATA_ROOT "/example:tlc", {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "edit",
        "operation" : "replace",
        "target" : "/list=libyang",
        "value" : {
          "example:list" : [{
            "name": "libyang",
            "choice1": "libyang-cpp"
          }]
        }
      }
    ]
  }
})") == Response{200, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "ok": [null]
  }
}
)"});

    REQUIRE(patch(RESTCONF_DATA_ROOT "/example:tlc", {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "edit",
        "operation" : "replace",
        "target" : "/list=libyang",
        "value" : {
          "example:list" : [{
            "name": "asdasdauisbdhaijbsdad",
            "choice1": "libyang-cpp"
          }]
        }
      }
    ]
  }
})") == Response{400, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "edit-status": {
      "edit": [
        {
          "edit-id": "edit",
          "errors": {
            "error": [
              {
                "error-type": "protocol",
                "error-tag": "invalid-value",
                "error-path": "/example:tlc/list[name='asdasdauisbdhaijbsdad']/name",
                "error-message": "List key mismatch between URI path ('libyang') and data ('asdasdauisbdhaijbsdad')."
              }
            ]
          }
        }
      ]
    }
  }
}
)"});
    EXPECT_CHANGE(
        CREATED("/example:ordered-lists/ll[.='4']", "4"),
        CREATED("/example:ordered-lists/ll[.='2']", "2"),
        CREATED("/example:ordered-lists/ll[.='6']", "6"),
        CREATED("/example:ordered-lists/ll[.='3']", "3"),
        CREATED("/example:ordered-lists/ll[.='1']", "1"));
    REQUIRE(patch(RESTCONF_DATA_ROOT "/example:ordered-lists", {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "edit-1",
        "operation" : "create",
        "target" : "/ll=4",
        "value" : {"example:ll" : ["4"]}
      },
      {
        "edit-id" : "edit-2",
        "operation" : "insert",
        "where" : "first",
        "target" : "/ll=2",
        "value" : {"example:ll" : ["2"]}
      },
      {
        "edit-id" : "edit-3",
        "operation" : "insert",
        "where" : "last",
        "target" : "/ll=6",
        "value" : {"example:ll" : ["6"]}
      },
      {
        "edit-id" : "edit-4",
        "operation" : "insert",
        "where" : "after",
        "point" : "/ll=2",
        "target" : "/ll=3",
        "value" : {"example:ll" : ["3"]}
      },
      {
        "edit-id" : "edit-5",
        "operation" : "insert",
        "where" : "before",
        "point" : "/ll=2",
        "target" : "/ll=1",
        "value" : {"example:ll" : ["1"]}
      }
    ]
  }
})") == Response{200, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "ok": [null]
  }
}
)"});

    REQUIRE(get(RESTCONF_DATA_ROOT "/example:ordered-lists", {AUTH_ROOT}) == Response{200, jsonHeaders, R"({
  "example:ordered-lists": {
    "ll": [
      "1",
      "2",
      "3",
      "4",
      "6"
    ]
  }
}
)"});

    EXPECT_CHANGE(
        MOVED("/example:ordered-lists/ll[.='2']", "2"),
        MOVED("/example:ordered-lists/ll[.='4']", "4"));
    REQUIRE(patch(RESTCONF_DATA_ROOT "/example:ordered-lists", {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "edit-1",
        "operation" : "move",
        "target" : "/ll=2",
        "where" : "after",
        "point" : "/ll=3"
      },
      {
        "edit-id" : "edit-2",
        "operation" : "move",
        "target" : "/ll=4",
        "where" : "first"
      }
    ]
  }
})") == Response{200, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "ok": [null]
  }
}
)"});

    REQUIRE(get(RESTCONF_DATA_ROOT "/example:ordered-lists", {AUTH_ROOT}) == Response{200, jsonHeaders, R"({
  "example:ordered-lists": {
    "ll": [
      "4",
      "1",
      "3",
      "2",
      "6"
    ]
  }
}
)"});

    // missing point with where=after
    REQUIRE(patch(RESTCONF_DATA_ROOT "/example:ordered-lists", {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "edit-1",
        "operation" : "move",
        "target" : "/ll=2",
        "where" : "after"
      }
    ]
  }
})") == Response{400, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "edit-status": {
      "edit": [
        {
          "edit-id": "edit-1",
          "errors": {
            "error": [
              {
                "error-type": "protocol",
                "error-tag": "invalid-value",
                "error-message": "Required leaf 'point' not set."
              }
            ]
          }
        }
      ]
    }
  }
}
)"});

    // point with where not set to after/before
    REQUIRE(patch(RESTCONF_DATA_ROOT "/example:ordered-lists", {AUTH_ROOT, CONTENT_TYPE_YANG_PATCH_JSON}, R"({
  "ietf-yang-patch:yang-patch" : {
    "patch-id" : "patch",
    "edit" : [
      {
        "edit-id" : "edit-1",
        "operation" : "move",
        "target" : "/ll=2",
        "where" : "first",
        "point" : "/ll=3"
      }
    ]
  }
})") == Response{400, jsonHeaders, R"({
  "ietf-yang-patch:yang-patch-status": {
    "patch-id": "patch",
    "edit-status": {
      "edit": [
        {
          "edit-id": "edit-1",
          "errors": {
            "error": [
              {
                "error-type": "protocol",
                "error-tag": "invalid-value",
                "error-message": "Leaf 'point' must always come with leaf 'where' set to 'before' or 'after'"
              }
            ]
          }
        }
      ]
    }
  }
}
)"});
}
