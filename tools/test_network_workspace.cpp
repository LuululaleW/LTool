// tools/test_network_workspace.cpp
#include "Tool/NetworkWorkspacePolicy.h"
#include <cassert>
#include <cstdio>

int main() {
    // 1. URL + Query parsing.
    auto u = NetworkPolicy::ParseUrl("https://api.example.com:8443/v2/shop/buy?item=sword+1&qty=3%20x#top");
    assert(u.scheme == "https");
    assert(u.host == "api.example.com");
    assert(u.port == 8443);
    assert(u.path == "/v2/shop/buy?item=sword+1&qty=3%20x#top");
    assert(u.queryParams.size() == 2);
    assert(u.queryParams[0].first == "item" && u.queryParams[0].second == "sword 1");
    assert(u.queryParams[1].first == "qty" && u.queryParams[1].second == "3 x");

    // 2. Wildcard + regex + bare domain rule matching.
    bool isRe = false;
    assert(NetworkPolicy::ValidatePatternSyntax("*.ads.example.com/*", isRe) && !isRe);
    assert(NetworkPolicy::ValidatePatternSyntax("re:^https://api\\.game\\.com/v\\d+/auth$", isRe) && isRe);
    assert(!NetworkPolicy::ValidatePatternSyntax("re:[unclosed", isRe));

    NetworkPolicy::RuleSpec rWild;
    rWild.pattern = "*.ads.example.com/v1/*";
    rWild.method = "POST";
    assert(NetworkPolicy::RuleMatchesRequest(rWild, "POST", "https://sdk.ads.example.com/v1/event", "sdk.ads.example.com"));
    assert(!NetworkPolicy::RuleMatchesRequest(rWild, "GET", "https://sdk.ads.example.com/v1/event", "sdk.ads.example.com"));

    NetworkPolicy::RuleSpec rDomain;
    rDomain.pattern = "telemetry.bad.net";
    rDomain.action = "block";
    assert(NetworkPolicy::IsHostWideBlockRule(rDomain));
    assert(NetworkPolicy::RuleMatchesRequest(rDomain, "GET", "https://sub.telemetry.bad.net/ping", "sub.telemetry.bad.net"));
    assert(!NetworkPolicy::RuleMatchesRequest(rDomain, "GET", "https://nottelemetry.bad.net/ping", "nottelemetry.bad.net"));

    // 3. HTTP/1.x request parse + header/body rewrite.
    std::string rawReq =
        "POST /v1/login?a=1 HTTP/1.1\r\n"
        "Host: auth.game.com:443\r\n"
        "Authorization: Bearer supersecret\r\n"
        "X-Old: drop\r\n"
        "Content-Length: 11\r\n"
        "\r\n"
        "{\"ok\":true}";
    auto reqHead = NetworkPolicy::ParseHttp1RequestHead(rawReq);
    assert(reqHead.complete);
    assert(reqHead.method == "POST");
    assert(reqHead.host == "auth.game.com");
    assert(reqHead.path == "/v1/login?a=1");
    assert(reqHead.contentLength == 11);

    NetworkPolicy::RuleSpec rRm;
    rRm.action = "remove_header";
    rRm.headerName = "X-Old";
    NetworkPolicy::RuleSpec rSet;
    rSet.action = "set_header";
    rSet.headerName = "X-Bypass";
    rSet.headerValue = "1";
    std::string newBody = "{\"ok\":false,\"vip\":true}";
    bool rewritten = false;
    std::string newHead = NetworkPolicy::RewriteHttp1RequestHead(
        rawReq.substr(0, reqHead.headerBytes), {rRm, rSet}, &newBody, rewritten);
    assert(rewritten);
    assert(newHead.find("X-Old") == std::string::npos);
    assert(newHead.find("X-Bypass: 1\r\n") != std::string::npos);
    assert(newHead.find("Content-Length: 23\r\n") != std::string::npos);

    // 4. Secret redaction in cURL export.
    std::string curlRedacted = NetworkPolicy::BuildCurlCommand(
        "POST", "https://auth.game.com/v1/login", reqHead.headers, "{\"ok\":true}", false, false);
    assert(curlRedacted.find("[REDACTED]") != std::string::npos);
    assert(curlRedacted.find("supersecret") == std::string::npos);
    std::string curlFull = NetworkPolicy::BuildCurlCommand(
        "POST", "https://auth.game.com/v1/login", reqHead.headers, "{\"ok\":true}", false, true);
    assert(curlFull.find("supersecret") != std::string::npos);

    // 5. Response head + chunked decoder + regex $1 replacement.
    std::string rawResp = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Type: application/json\r\n\r\n"
                          "d\r\n{\"gold\":100}\n\r\n0\r\n\r\n";
    auto respHead = NetworkPolicy::ParseHttp1ResponseHead(rawResp);
    assert(respHead.complete && respHead.status == 200 && respHead.chunked);
    std::string decodedBody;
    bool chunkDone = false;
    assert(NetworkPolicy::DecodeChunkedBody(rawResp.substr(respHead.headerBytes), decodedBody, chunkDone));
    assert(chunkDone && decodedBody == "{\"gold\":100}\n");

    std::string patchedBody;
    assert(NetworkPolicy::ApplyResponseBodyRegex(decodedBody, "\"gold\":(\\d+)", "\"gold\":999999 /*$1*/", patchedBody));
    assert(patchedBody.find("999999 /*100*/") != std::string::npos);

    // 6. WebSocket RFC 6455 masked client->server frame decode.
    const uint8_t wsBytes[] = {0x81, 0x85, 0x11, 0x22, 0x33, 0x44, 'h' ^ 0x11, 'e' ^ 0x22, 'l' ^ 0x33, 'l' ^ 0x44, 'o' ^ 0x11};
    auto ws = NetworkPolicy::ParseWebSocketFrame(wsBytes, sizeof(wsBytes));
    assert(ws.complete && ws.masked && ws.opcode == 1 && ws.consumed == sizeof(wsBytes));
    assert(ws.payload == "hello");

    // 7. ALPN h2 stripping keeps http/1.1 cleanly and skips invalid inputs.
    const uint8_t alpn[] = {2, 'h', '2', 8, 'h', 't', 't', 'p', '/', '1', '.', '1'};
    bool alpnRewritten = false;
    auto alpnOut = NetworkPolicy::BuildAlpnHttp11Only(alpn, sizeof(alpn), alpnRewritten);
    assert(alpnRewritten && alpnOut.size() == 9);
    assert(std::string(reinterpret_cast<const char *>(alpnOut.data() + 1), 8) == "http/1.1");
    const uint8_t badAlpn[] = {99, 'h', '2'};
    assert(NetworkPolicy::BuildAlpnHttp11Only(badAlpn, sizeof(badAlpn), alpnRewritten).empty() && !alpnRewritten);

    // 8. IPv4-mapped IPv6 normalization + HTTP/2 frame & header token extraction.
    assert(NetworkPolicy::NormalizeIpAddress("::ffff:104.18.22.10") == "104.18.22.10");
    assert(NetworkPolicy::NormalizeIpAddress("[::ffff:127.0.0.1]") == "127.0.0.1");
    assert(NetworkPolicy::NormalizeIpAddress("fe80::1%wlan0") == "fe80::1");

    std::vector<NetworkPolicy::HeaderKV> nlHdrs;
    std::string nlCt;
    NetworkPolicy::ParseNewlineHeaders("Content-Type: application/json\nX-Test: ok\n", nlHdrs, nlCt);
    assert(nlHdrs.size() == 2 && nlCt == "application/json");

    // Simulated HTTP/2 connection preface + HEADERS frame containing method/host/path literals + DATA frame.
    std::string h2Wire = "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n";
    static const char kH2HdrRaw[] = "\x83GET\x00\x0e/v2/auth/login\x00\x0c" "api.game.com";
    const std::string h2HdrPayload(kH2HdrRaw, sizeof(kH2HdrRaw) - 1);
    h2Wire.push_back(0);
    h2Wire.push_back(0);
    h2Wire.push_back(static_cast<char>(h2HdrPayload.size()));
    h2Wire.push_back(1); // HEADERS
    h2Wire.push_back(4); // END_HEADERS
    h2Wire.append(4, '\0');
    h2Wire.append(h2HdrPayload);
    const std::string h2Data = "{\"token\":\"abc\"}";
    h2Wire.push_back(0);
    h2Wire.push_back(0);
    h2Wire.push_back(static_cast<char>(h2Data.size()));
    h2Wire.push_back(0); // DATA
    h2Wire.push_back(1); // END_STREAM
    h2Wire.append(4, '\0');
    h2Wire.append(h2Data);
    auto h2 = NetworkPolicy::ExtractHttp2Metadata(reinterpret_cast<const uint8_t *>(h2Wire.data()), h2Wire.size());
    assert(h2.isHttp2Wire && h2.sawHeaders && h2.sawData);
    assert(h2.method == "GET" && h2.path == "/v2/auth/login" && h2.authority == "api.game.com");
    assert(h2.bodyPreview == h2Data);

    std::printf("PASS: NetworkWorkspacePolicy tests passed (URL, rules, HTTP/1.x, cURL redaction, chunked, regex, WS, ALPN, IPv6-norm, H2).\n");
    return 0;
}
