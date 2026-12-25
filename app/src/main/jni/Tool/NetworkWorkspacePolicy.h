// app/src/main/jni/Tool/NetworkWorkspacePolicy.h
#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <regex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace NetworkPolicy {

struct UrlParts {
    std::string scheme = "https";
    std::string host;
    int port = 0;
    std::string path = "/";
    std::vector<std::pair<std::string, std::string>> queryParams;
};

struct HeaderKV {
    std::string name;
    std::string value;
};

struct RuleSpec {
    uint64_t id = 0;
    std::string name;
    std::string method = "*";
    std::string pattern;
    std::string action = "block"; // block | delay | set_header | remove_header | replace_request_body | mock_response | replace_response_body
    std::string headerName;
    std::string headerValue;
    int delayMs = 0;
    std::string requestBody;
    int responseStatus = 200;
    std::vector<HeaderKV> responseHeaders;
    std::string responseBody;
    std::string find;
    std::string replacement;
    bool enabled = true;
    uint64_t hits = 0;
};

struct HttpRequestHead {
    bool complete = false;
    size_t headerBytes = 0;
    std::string method;
    std::string path = "/";
    std::string httpVersion = "HTTP/1.1";
    std::string host;
    int64_t contentLength = -1;
    bool chunked = false;
    bool upgradeWebsocket = false;
    std::vector<HeaderKV> headers;
};

struct HttpResponseHead {
    bool complete = false;
    size_t headerBytes = 0;
    std::string httpVersion = "HTTP/1.1";
    int status = 0;
    std::string statusText;
    int64_t contentLength = -1;
    bool chunked = false;
    bool gzip = false;
    bool upgradeWebsocket = false;
    std::string contentType;
    std::vector<HeaderKV> headers;
};

struct WsParsedFrame {
    bool complete = false;
    bool needMore = false;
    bool invalid = false;
    size_t consumed = 0;
    uint8_t opcode = 0;
    bool fin = true;
    bool masked = false;
    std::string payload;
};

inline std::string LowerAscii(std::string s) {
    for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

inline std::string UpperAscii(std::string s) {
    for (char &c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

inline std::string TrimAscii(const std::string &s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    const size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

inline std::string UrlDecode(const std::string &in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '+') {
            out.push_back(' ');
        } else if (in[i] == '%' && i + 2 < in.size()) {
            auto hexVal = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            int hi = hexVal(in[i + 1]);
            int lo = hexVal(in[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
            out.push_back(in[i]);
        } else {
            out.push_back(in[i]);
        }
    }
    return out;
}

inline UrlParts ParseUrl(const std::string &url) {
    UrlParts p;
    if (url.empty()) return p;
    size_t pos = 0;
    size_t schemeEnd = url.find("://");
    if (schemeEnd != std::string::npos) {
        p.scheme = LowerAscii(url.substr(0, schemeEnd));
        pos = schemeEnd + 3;
    }
    size_t pathStart = url.find_first_of("/?#", pos);
    std::string authority = (pathStart == std::string::npos) ? url.substr(pos) : url.substr(pos, pathStart - pos);
    if (pathStart != std::string::npos) p.path = url.substr(pathStart);

    size_t at = authority.rfind('@');
    if (at != std::string::npos) authority = authority.substr(at + 1);
    if (!authority.empty() && authority.front() == '[') {
        size_t close = authority.find(']');
        if (close != std::string::npos) {
            p.host = LowerAscii(authority.substr(1, close - 1));
            if (close + 1 < authority.size() && authority[close + 1] == ':') {
                p.port = std::atoi(authority.c_str() + close + 2);
            }
        } else {
            p.host = LowerAscii(authority);
        }
    } else {
        size_t colon = authority.rfind(':');
        if (colon != std::string::npos) {
            p.host = LowerAscii(authority.substr(0, colon));
            p.port = std::atoi(authority.c_str() + colon + 1);
        } else {
            p.host = LowerAscii(authority);
        }
    }

    size_t q = p.path.find('?');
    if (q != std::string::npos) {
        size_t hash = p.path.find('#', q);
        std::string qs = (hash == std::string::npos) ? p.path.substr(q + 1) : p.path.substr(q + 1, hash - q - 1);
        size_t cur = 0;
        while (cur <= qs.size() && p.queryParams.size() < 128) {
            size_t amp = qs.find('&', cur);
            std::string seg = (amp == std::string::npos) ? qs.substr(cur) : qs.substr(cur, amp - cur);
            if (!seg.empty()) {
                size_t eq = seg.find('=');
                if (eq == std::string::npos) p.queryParams.push_back({UrlDecode(seg), ""});
                else p.queryParams.push_back({UrlDecode(seg.substr(0, eq)), UrlDecode(seg.substr(eq + 1))});
            }
            if (amp == std::string::npos) break;
            cur = amp + 1;
        }
    }
    return p;
}

inline std::vector<HeaderKV> ParseFormPairs(const std::string &body) {
    std::vector<HeaderKV> out;
    size_t cur = 0;
    while (cur <= body.size() && out.size() < 128) {
        size_t amp = body.find('&', cur);
        std::string seg = (amp == std::string::npos) ? body.substr(cur) : body.substr(cur, amp - cur);
        if (!seg.empty()) {
            size_t eq = seg.find('=');
            if (eq == std::string::npos) out.push_back({UrlDecode(seg), ""});
            else out.push_back({UrlDecode(seg.substr(0, eq)), UrlDecode(seg.substr(eq + 1))});
        }
        if (amp == std::string::npos) break;
        cur = amp + 1;
    }
    return out;
}

inline bool LooksRegexPattern(const std::string &pat) {
    if (pat.rfind("re:", 0) == 0) return true;
    // Detect explicit regex anchors or escapes while treating typical * / ? wildcards safely as globs unless regex tokens appear.
    return pat.find('^') != std::string::npos || pat.find('$') != std::string::npos ||
           pat.find('(') != std::string::npos || pat.find('[') != std::string::npos ||
           pat.find('\\') != std::string::npos;
}

inline bool ValidatePatternSyntax(const std::string &raw, bool &outIsRegex) {
    std::string pat = TrimAscii(raw);
    if (pat.empty()) return false;
    outIsRegex = LooksRegexPattern(pat);
    if (!outIsRegex) return true;
    std::string expr = (pat.rfind("re:", 0) == 0) ? pat.substr(3) : pat;
    try {
        std::regex re(expr, std::regex_constants::ECMAScript | std::regex_constants::icase);
        (void)re;
        return true;
    } catch (const std::regex_error &) {
        return false;
    }
}

inline bool WildcardMatchIcase(const std::string &pat, const std::string &text) {
    size_t pi = 0, ti = 0, star = std::string::npos, matchTi = 0;
    while (ti < text.size()) {
        if (pi < pat.size() && (pat[pi] == '?' || std::tolower(static_cast<unsigned char>(pat[pi])) ==
                                                   std::tolower(static_cast<unsigned char>(text[ti])))) {
            ++pi;
            ++ti;
        } else if (pi < pat.size() && pat[pi] == '*') {
            star = pi++;
            matchTi = ti;
        } else if (star != std::string::npos) {
            pi = star + 1;
            ti = ++matchTi;
        } else {
            return false;
        }
    }
    while (pi < pat.size() && pat[pi] == '*') ++pi;
    return pi == pat.size();
}

inline std::string StripSchemePrefix(std::string s) {
    size_t p = s.find("://");
    return (p != std::string::npos) ? s.substr(p + 3) : s;
}

inline bool DomainMatchesBarePattern(const std::string &patRaw, const std::string &domain) {
    std::string pat = LowerAscii(TrimAscii(patRaw));
    if (pat.empty() || domain.empty()) return false;
    if (pat.front() == '.') pat = pat.substr(1);
    if (pat.rfind("*.", 0) == 0) pat = pat.substr(2);
    if (pat.empty()) return false;
    if (domain == pat) return true;
    return domain.size() > pat.size() + 1 &&
           domain.compare(domain.size() - pat.size(), pat.size(), pat) == 0 &&
           domain[domain.size() - pat.size() - 1] == '.';
}

inline bool MatchUrlPattern(const std::string &patternRaw, const std::string &url, const std::string &host) {
    std::string pat = TrimAscii(patternRaw);
    if (pat.empty()) return false;
    if (LooksRegexPattern(pat)) {
        std::string expr = (pat.rfind("re:", 0) == 0) ? pat.substr(3) : pat;
        try {
            std::regex re(expr, std::regex_constants::ECMAScript | std::regex_constants::icase);
            return std::regex_search(url, re);
        } catch (const std::regex_error &) {
            return false;
        }
    }
    // Wildcards match either full URL or scheme-stripped authority/path.
    if (pat.find('*') != std::string::npos || pat.find('?') != std::string::npos) {
        if (pat.find("://") != std::string::npos) return WildcardMatchIcase(pat, url);
        if (pat.find('/') == std::string::npos) {
            if (DomainMatchesBarePattern(pat, host)) return true;
            return WildcardMatchIcase(pat, host);
        }
        return WildcardMatchIcase(pat, StripSchemePrefix(url)) || WildcardMatchIcase(pat, url);
    }
    // Plain host or prefix/substring match.
    if (pat.find("://") != std::string::npos) {
        return LowerAscii(url).find(LowerAscii(pat)) != std::string::npos;
    }
    if (pat.find('/') == std::string::npos) {
        return DomainMatchesBarePattern(pat, host) || LowerAscii(host) == LowerAscii(pat);
    }
    return LowerAscii(StripSchemePrefix(url)).find(LowerAscii(pat)) != std::string::npos;
}

inline bool RuleMatchesRequest(const RuleSpec &rule, const std::string &method, const std::string &url,
                               const std::string &host) {
    if (!rule.enabled) return false;
    std::string m = TrimAscii(rule.method);
    if (!m.empty() && m != "*" && UpperAscii(m) != UpperAscii(method)) return false;
    return MatchUrlPattern(rule.pattern, url, host);
}

inline bool IsHostWideBlockRule(const RuleSpec &rule) {
    if (!rule.enabled || rule.action != "block") return false;
    std::string m = TrimAscii(rule.method);
    if (!m.empty() && m != "*") return false;
    std::string p = TrimAscii(rule.pattern);
    if (p.empty() || LooksRegexPattern(p)) return false;
    if (p.find("://") != std::string::npos) return false;
    if (p.find('/') != std::string::npos && p.find("/*") != p.size() - 2) return false;
    return true;
}

inline bool IsSensitiveHeader(const std::string &name) {
    std::string low = LowerAscii(TrimAscii(name));
    static const char *const kKeys[] = {
        "authorization", "proxy-authorization", "cookie", "set-cookie", "secret",
        "api-key",       "apikey",              "api_key", "session",   "auth",
        "signature",     "csrf",                "token",   "passwd",    "x-api-key",
    };
    for (const char *k : kKeys) {
        if (low.find(k) != std::string::npos) return true;
    }
    return false;
}

inline std::string ShellSingleQuote(const std::string &s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out.push_back(c);
    }
    out.push_back('\'');
    return out;
}

inline std::string BuildCurlCommand(const std::string &method, const std::string &url,
                                    const std::vector<HeaderKV> &headers, const std::string &body,
                                    bool isBinaryBody, bool includeSecrets) {
    std::ostringstream os;
    os << "curl -X " << (method.empty() ? "GET" : method) << ' ' << ShellSingleQuote(url);
    for (const auto &h : headers) {
        if (LowerAscii(h.name) == "content-length") continue;
        std::string val = (!includeSecrets && IsSensitiveHeader(h.name)) ? "[REDACTED]" : h.value;
        os << " \\\n  -H " << ShellSingleQuote(h.name + ": " + val);
    }
    if (!body.empty()) {
        if (isBinaryBody) {
            os << " \\\n  --data-binary @- # (" << body.size() << " bytes binary)";
        } else {
            os << " \\\n  -d " << ShellSingleQuote(body);
        }
    }
    return os.str();
}

inline std::string ClassifyContentKind(const std::string &contentType, const std::string &body,
                                       const std::string &urlPath = {}) {
    std::string ct = LowerAscii(contentType);
    std::string p = LowerAscii(urlPath);
    if (ct.find("json") != std::string::npos || ct.find("+json") != std::string::npos) return "json";
    if (ct.find("image/") != std::string::npos) return "image";
    if (ct.find("html") != std::string::npos) return "html";
    if (ct.find("font/") != std::string::npos || ct.find("woff") != std::string::npos ||
        ct.find("truetype") != std::string::npos || ct.find("opentype") != std::string::npos) {
        return "font";
    }
    if (ct.find("audio/") != std::string::npos || ct.find("video/") != std::string::npos ||
        ct.find("mpegurl") != std::string::npos) {
        return "media";
    }
    if (ct.find("text/") != std::string::npos || ct.find("javascript") != std::string::npos ||
        ct.find("ecmascript") != std::string::npos || ct.find("xml") != std::string::npos ||
        ct.find("x-www-form-urlencoded") != std::string::npos) {
        return "text";
    }
    std::string tr = TrimAscii(body);
    if (!tr.empty() && (tr.front() == '{' || tr.front() == '[')) return "json";
    if (p.find(".png") != std::string::npos || p.find(".jpg") != std::string::npos ||
        p.find(".jpeg") != std::string::npos || p.find(".webp") != std::string::npos) {
        return "image";
    }
    return "other";
}

inline bool StartsWithHttpMethod(const char *data, size_t len) {
    if (!data || len < 5) return false;
    static const char *const kVerbs[] = {"GET ", "POST ", "PUT ", "DELETE ", "PATCH ", "HEAD ", "OPTIONS "};
    for (const char *v : kVerbs) {
        size_t vl = std::strlen(v);
        if (len >= vl && std::memcmp(data, v, vl) == 0) return true;
    }
    return false;
}

inline HttpRequestHead ParseHttp1RequestHead(const std::string &buf) {
    HttpRequestHead out;
    size_t hdrEnd = buf.find("\r\n\r\n");
    if (hdrEnd == std::string::npos) return out;
    size_t lineEnd = buf.find("\r\n");
    if (lineEnd == std::string::npos || lineEnd > hdrEnd) return out;
    std::string reqLine = buf.substr(0, lineEnd);
    size_t sp1 = reqLine.find(' ');
    size_t sp2 = (sp1 == std::string::npos) ? std::string::npos : reqLine.find(' ', sp1 + 1);
    if (sp1 == std::string::npos) return out;
    out.method = UpperAscii(reqLine.substr(0, sp1));
    if (sp2 == std::string::npos) {
        out.path = reqLine.substr(sp1 + 1);
    } else {
        out.path = reqLine.substr(sp1 + 1, sp2 - sp1 - 1);
        out.httpVersion = reqLine.substr(sp2 + 1);
    }
    out.headerBytes = hdrEnd + 4;

    size_t pos = lineEnd + 2;
    while (pos < hdrEnd) {
        size_t next = buf.find("\r\n", pos);
        if (next == std::string::npos || next > hdrEnd) next = hdrEnd;
        std::string line = buf.substr(pos, next - pos);
        size_t colon = line.find(':');
        if (colon != std::string::npos) {
            std::string name = TrimAscii(line.substr(0, colon));
            std::string value = TrimAscii(line.substr(colon + 1));
            std::string low = LowerAscii(name);
            if (low == "host") out.host = LowerAscii(value);
            else if (low == "content-length") {
                try { out.contentLength = std::stoll(value); } catch (...) {}
            } else if (low == "transfer-encoding" && LowerAscii(value).find("chunked") != std::string::npos) {
                out.chunked = true;
            } else if (low == "upgrade" && LowerAscii(value).find("websocket") != std::string::npos) {
                out.upgradeWebsocket = true;
            }
            out.headers.push_back({std::move(name), std::move(value)});
        }
        pos = next + 2;
    }
    // Strip port from Host if followed by standard path logic; keep separate authority handling cleanly.
    size_t colon = out.host.rfind(':');
    if (colon != std::string::npos && out.host.find(']') == std::string::npos) {
        out.host = out.host.substr(0, colon);
    }
    out.complete = true;
    return out;
}

inline HttpResponseHead ParseHttp1ResponseHead(const std::string &buf) {
    HttpResponseHead out;
    size_t hdrEnd = buf.find("\r\n\r\n");
    if (hdrEnd == std::string::npos) return out;
    size_t lineEnd = buf.find("\r\n");
    if (lineEnd == std::string::npos || lineEnd > hdrEnd) return out;
    std::string statusLine = buf.substr(0, lineEnd);
    if (statusLine.rfind("HTTP/", 0) != 0) return out;
    size_t sp1 = statusLine.find(' ');
    if (sp1 == std::string::npos) return out;
    out.httpVersion = statusLine.substr(0, sp1);
    size_t codeStart = statusLine.find_first_not_of(' ', sp1);
    if (codeStart == std::string::npos) return out;
    size_t sp2 = statusLine.find(' ', codeStart);
    try {
        out.status = std::stoi(sp2 == std::string::npos ? statusLine.substr(codeStart)
                                                        : statusLine.substr(codeStart, sp2 - codeStart));
    } catch (...) {
        return out;
    }
    if (sp2 != std::string::npos) out.statusText = TrimAscii(statusLine.substr(sp2 + 1));
    out.headerBytes = hdrEnd + 4;

    size_t pos = lineEnd + 2;
    while (pos < hdrEnd) {
        size_t next = buf.find("\r\n", pos);
        if (next == std::string::npos || next > hdrEnd) next = hdrEnd;
        std::string line = buf.substr(pos, next - pos);
        size_t colon = line.find(':');
        if (colon != std::string::npos) {
            std::string name = TrimAscii(line.substr(0, colon));
            std::string value = TrimAscii(line.substr(colon + 1));
            std::string low = LowerAscii(name);
            if (low == "content-length") {
                try { out.contentLength = std::stoll(value); } catch (...) {}
            } else if (low == "transfer-encoding" && LowerAscii(value).find("chunked") != std::string::npos) {
                out.chunked = true;
            } else if (low == "content-encoding" && LowerAscii(value).find("gzip") != std::string::npos) {
                out.gzip = true;
            } else if (low == "content-type") {
                out.contentType = value;
            } else if (low == "upgrade" && LowerAscii(value).find("websocket") != std::string::npos) {
                out.upgradeWebsocket = true;
            }
            out.headers.push_back({std::move(name), std::move(value)});
        }
        pos = next + 2;
    }
    out.complete = true;
    return out;
}

inline bool DecodeChunkedBody(const std::string &raw, std::string &decodedOut, bool &completeOut) {
    decodedOut.clear();
    completeOut = false;
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t crlf = raw.find("\r\n", pos);
        if (crlf == std::string::npos) return true; // partial chunk header
        std::string hexStr = raw.substr(pos, crlf - pos);
        size_t semi = hexStr.find(';');
        if (semi != std::string::npos) hexStr = hexStr.substr(0, semi);
        hexStr = TrimAscii(hexStr);
        if (hexStr.empty()) return false;
        size_t chunkLen = 0;
        for (char c : hexStr) {
            chunkLen <<= 4;
            if (c >= '0' && c <= '9') chunkLen |= static_cast<size_t>(c - '0');
            else if (c >= 'a' && c <= 'f') chunkLen |= static_cast<size_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') chunkLen |= static_cast<size_t>(c - 'A' + 10);
            else return false;
            if (chunkLen > 32 * 1024 * 1024) return false;
        }
        pos = crlf + 2;
        if (chunkLen == 0) {
            if (pos + 2 <= raw.size() && raw.find("\r\n", pos) != std::string::npos) completeOut = true;
            else if (pos == raw.size()) completeOut = false;
            return true;
        }
        if (pos + chunkLen > raw.size()) {
            decodedOut.append(raw, pos, raw.size() - pos);
            return true;
        }
        decodedOut.append(raw, pos, chunkLen);
        pos += chunkLen;
        if (pos + 2 <= raw.size() && raw[pos] == '\r' && raw[pos + 1] == '\n') pos += 2;
        else if (pos == raw.size()) return true;
        else return false;
    }
    return true;
}

inline std::string RewriteHttp1RequestHead(const std::string &origHeadWithDelimiter, const std::vector<RuleSpec> &matched,
                                         const std::string *newBody, bool &anyRewrittenOut) {
    anyRewrittenOut = false;
    HttpRequestHead head = ParseHttp1RequestHead(origHeadWithDelimiter);
    if (!head.complete) return origHeadWithDelimiter;
    std::vector<HeaderKV> hdrs = head.headers;

    for (const auto &r : matched) {
        if (r.action == "remove_header" && !r.headerName.empty()) {
            std::string target = LowerAscii(TrimAscii(r.headerName));
            auto prevSize = hdrs.size();
            hdrs.erase(std::remove_if(hdrs.begin(), hdrs.end(),
                                      [&](const HeaderKV &kv) { return LowerAscii(kv.name) == target; }),
                       hdrs.end());
            if (hdrs.size() != prevSize) anyRewrittenOut = true;
        } else if (r.action == "set_header" && !r.headerName.empty()) {
            std::string target = LowerAscii(TrimAscii(r.headerName));
            bool found = false;
            for (auto &kv : hdrs) {
                if (LowerAscii(kv.name) == target) {
                    kv.value = r.headerValue;
                    found = true;
                }
            }
            if (!found) hdrs.push_back({r.headerName, r.headerValue});
            anyRewrittenOut = true;
        } else if (r.action == "replace_request_body") {
            anyRewrittenOut = true;
        }
    }
    if (newBody != nullptr) {
        bool hasCL = false;
        std::string clStr = std::to_string(newBody->size());
        for (auto &kv : hdrs) {
            if (LowerAscii(kv.name) == "content-length") {
                kv.value = clStr;
                hasCL = true;
            }
        }
        if (!hasCL) hdrs.push_back({"Content-Length", clStr});
        anyRewrittenOut = true;
    }
    if (!anyRewrittenOut) return origHeadWithDelimiter;

    size_t lineEnd = origHeadWithDelimiter.find("\r\n");
    std::ostringstream os;
    os << origHeadWithDelimiter.substr(0, lineEnd) << "\r\n";
    for (const auto &kv : hdrs) os << kv.name << ": " << kv.value << "\r\n";
    os << "\r\n";
    return os.str();
}

inline bool ApplyResponseBodyRegex(const std::string &body, const std::string &findExpr,
                                   const std::string &replacement, std::string &outBody) {
    if (findExpr.empty() || body.size() > 4 * 1024 * 1024) return false;
    try {
        std::regex re(findExpr, std::regex_constants::ECMAScript);
        if (!std::regex_search(body, re)) return false;
        outBody = std::regex_replace(body, re, replacement);
        return outBody != body;
    } catch (const std::regex_error &) {
        return false;
    }
}

inline std::string BuildHttp1MockWire(int statusCode, const std::vector<HeaderKV> &headers, const std::string &body) {
    int code = std::max(100, std::min(999, statusCode));
    std::ostringstream os;
    os << "HTTP/1.1 " << code << " OK\r\n";
    bool hasCL = false;
    bool hasConn = false;
    bool hasCT = false;
    for (const auto &h : headers) {
        std::string low = LowerAscii(h.name);
        if (low == "content-length") hasCL = true;
        else if (low == "connection") hasConn = true;
        else if (low == "content-type") hasCT = true;
        if (low == "transfer-encoding" || low == "content-encoding") continue;
        os << h.name << ": " << h.value << "\r\n";
    }
    if (!hasCT) os << "Content-Type: application/json; charset=utf-8\r\n";
    if (!hasCL) os << "Content-Length: " << body.size() << "\r\n";
    if (!hasConn) os << "Connection: close\r\n";
    os << "\r\n" << body;
    return os.str();
}

inline WsParsedFrame ParseWebSocketFrame(const uint8_t *data, size_t len) {
    WsParsedFrame f;
    if (!data || len < 2) {
        f.needMore = true;
        return f;
    }
    uint8_t b0 = data[0];
    uint8_t b1 = data[1];
    f.fin = (b0 & 0x80u) != 0;
    f.opcode = static_cast<uint8_t>(b0 & 0x0Fu);
    f.masked = (b1 & 0x80u) != 0;
    uint64_t plen = static_cast<uint64_t>(b1 & 0x7Fu);
    size_t hdr = 2;
    if (plen == 126) {
        if (len < 4) { f.needMore = true; return f; }
        plen = (static_cast<uint64_t>(data[2]) << 8) | static_cast<uint64_t>(data[3]);
        hdr = 4;
    } else if (plen == 127) {
        if (len < 10) { f.needMore = true; return f; }
        plen = 0;
        for (int i = 0; i < 8; ++i) plen = (plen << 8) | data[2 + i];
        hdr = 10;
    }
    if (plen > 8 * 1024 * 1024) {
        f.invalid = true;
        return f;
    }
    size_t maskLen = f.masked ? 4 : 0;
    size_t total = hdr + maskLen + static_cast<size_t>(plen);
    if (len < total) {
        f.needMore = true;
        return f;
    }
    const uint8_t *maskKey = f.masked ? (data + hdr) : nullptr;
    const uint8_t *payPtr = data + hdr + maskLen;
    size_t cap = std::min<size_t>(static_cast<size_t>(plen), 65536);
    f.payload.resize(cap);
    for (size_t i = 0; i < cap; ++i) {
        f.payload[i] = static_cast<char>(f.masked ? (payPtr[i] ^ maskKey[i & 3]) : payPtr[i]);
    }
    f.consumed = total;
    f.complete = true;
    return f;
}

inline std::vector<uint8_t> BuildAlpnHttp11Only(const uint8_t *protos, size_t len, bool &rewrittenOut) {
    rewrittenOut = false;
    if (!protos || len == 0 || len > 512) return {};
    std::vector<uint8_t> kept;
    bool sawH2 = false;
    bool sawHttp11 = false;
    size_t i = 0;
    while (i < len) {
        size_t plen = protos[i];
        if (plen == 0 || i + 1 + plen > len) return {}; // invalid wire encoding -> do not alter
        std::string item(reinterpret_cast<const char *>(protos + i + 1), plen);
        if (item == "h2" || item == "h2c" || item == "spdy/3" || item == "spdy/3.1") {
            sawH2 = true;
        } else {
            if (item == "http/1.1") sawHttp11 = true;
            kept.push_back(static_cast<uint8_t>(plen));
            kept.insert(kept.end(), item.begin(), item.end());
        }
        i += 1 + plen;
    }
    if (!sawH2 || !sawHttp11 || kept.empty()) return {};
    rewrittenOut = true;
    return kept;
}

inline std::string FormatIsoUtcMs(int64_t epochMs) {
    time_t sec = static_cast<time_t>(epochMs / 1000);
    int ms = static_cast<int>(epochMs % 1000);
    if (ms < 0) {
        ms += 1000;
        sec -= 1;
    }
    struct tm t{};
#if defined(_WIN32)
    gmtime_s(&t, &sec);
#else
    gmtime_r(&sec, &t);
#endif
    char buf[40]{};
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
                  t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, ms);
    return buf;
}

inline std::string FormatDurationMs(int64_t ms) {
    if (ms < 0) return "...";
    char buf[32]{};
    if (ms >= 1000) std::snprintf(buf, sizeof(buf), "%.2f s", static_cast<double>(ms) / 1000.0);
    else std::snprintf(buf, sizeof(buf), "%.0f ms", static_cast<double>(ms));
    return buf;
}

inline std::string FormatByteSize(size_t n) {
    char buf[32]{};
    if (n >= 1024 * 1024) std::snprintf(buf, sizeof(buf), "%.2f MB", static_cast<double>(n) / (1024.0 * 1024.0));
    else if (n >= 1024) std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(n) / 1024.0);
    else std::snprintf(buf, sizeof(buf), "%zu B", n);
    return buf;
}

inline std::string NormalizeIpAddress(const std::string &raw) {
    std::string s = LowerAscii(TrimAscii(raw));
    if (s.empty()) return {};
    if (s.front() == '[' && s.back() == ']' && s.size() >= 2) s = s.substr(1, s.size() - 2);
    const size_t zone = s.find('%');
    if (zone != std::string::npos) s.resize(zone);
    if (s.rfind("::ffff:", 0) == 0 && s.size() > 7) s = s.substr(7);
    return s;
}

inline void ParseNewlineHeaders(const std::string &raw, std::vector<HeaderKV> &out, std::string &outContentType) {
    out.clear();
    outContentType.clear();
    std::istringstream is(raw);
    std::string line;
    while (std::getline(is, line)) {
        line = TrimAscii(line);
        if (line.empty()) continue;
        const size_t col = line.find(':');
        if (col == std::string::npos || col == 0) continue;
        std::string n = TrimAscii(line.substr(0, col));
        std::string v = TrimAscii(line.substr(col + 1));
        if (n.empty()) continue;
        if (LowerAscii(n) == "content-type" && outContentType.empty()) outContentType = v;
        out.push_back({std::move(n), std::move(v)});
    }
}

struct Http2ProbeResult {
    bool isHttp2Wire = false;
    bool sawHeaders = false;
    bool sawData = false;
    std::string method;
    std::string authority;
    std::string path;
    std::string bodyPreview;
};

inline Http2ProbeResult ExtractHttp2Metadata(const uint8_t *data, size_t len) {
    Http2ProbeResult out;
    if (!data || len == 0) return out;
    size_t pos = 0;
    if (len >= 24 && std::memcmp(data, "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n", 24) == 0) {
        out.isHttp2Wire = true;
        pos = 24;
    } else if (len >= 14 && std::memcmp(data, "PRI * HTTP/2.0", 14) == 0) {
        out.isHttp2Wire = true;
        return out;
    }

    auto collectPrintableTokens = [&](const uint8_t *p, size_t n) {
        std::vector<std::string> tokens;
        std::string cur;
        for (size_t i = 0; i < n; ++i) {
            const uint8_t ch = p[i];
            if (ch >= 0x20 && ch <= 0x7E) {
                cur.push_back(static_cast<char>(ch));
            } else {
                if (cur.size() >= 2) tokens.push_back(cur);
                cur.clear();
            }
        }
        if (cur.size() >= 2) tokens.push_back(cur);
        for (const auto &tok : tokens) {
            std::string up = UpperAscii(tok);
            if (out.method.empty() &&
                (up == "GET" || up == "POST" || up == "PUT" || up == "DELETE" || up == "PATCH" || up == "HEAD" || up == "OPTIONS")) {
                out.method = up;
            } else if (out.path.empty() && tok.size() >= 2 && tok.front() == '/') {
                size_t sp = tok.find(' ');
                out.path = (sp == std::string::npos) ? tok : tok.substr(0, sp);
            } else if (out.authority.empty() && tok.find('.') != std::string::npos &&
                       tok.find('/') == std::string::npos && tok.find(' ') == std::string::npos && tok.size() <= 128) {
                bool validHost = true;
                for (char c : tok) {
                    const unsigned char uc = static_cast<unsigned char>(c);
                    if (!(std::isalnum(uc) || c == '.' || c == '-' || c == ':')) {
                        validHost = false;
                        break;
                    }
                }
                if (validHost) {
                    size_t colon = tok.find(':');
                    out.authority = LowerAscii((colon == std::string::npos) ? tok : tok.substr(0, colon));
                }
            }
        }
    };

    while (pos + 9 <= len) {
        const uint32_t frameLen = (static_cast<uint32_t>(data[pos]) << 16) |
                                  (static_cast<uint32_t>(data[pos + 1]) << 8) |
                                  static_cast<uint32_t>(data[pos + 2]);
        const uint8_t ftype = data[pos + 3];
        if (frameLen > 262144 || ftype > 12) break;
        if (pos + 9 + frameLen > len) {
            // Partial frame — still mark HTTP/2 if we parsed at least one header or preface
            if (ftype == 1 || ftype == 4 || ftype == 8) out.isHttp2Wire = true;
            if (ftype == 1 && pos + 9 < len) {
                out.sawHeaders = true;
                collectPrintableTokens(data + pos + 9, len - (pos + 9));
            }
            break;
        }
        out.isHttp2Wire = true;
        const uint8_t *payload = data + pos + 9;
        if (ftype == 1) { // HEADERS
            out.sawHeaders = true;
            collectPrintableTokens(payload, frameLen);
        } else if (ftype == 0 && frameLen > 0) { // DATA
            out.sawData = true;
            if (out.bodyPreview.size() < 4096) {
                const size_t take = std::min<size_t>(frameLen, 4096 - out.bodyPreview.size());
                out.bodyPreview.append(reinterpret_cast<const char *>(payload), take);
            }
        }
        pos += 9 + frameLen;
    }
    return out;
}

} // namespace NetworkPolicy
