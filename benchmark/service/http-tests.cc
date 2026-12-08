/**
 * @file http-tests.cc
 * @brief Checks HTTP request parsing and response framing.
 */

#include "protocol-tests.h"

#include "../../components/service/protocol/http/http-parser.h"

namespace XOS::Service::Tests {
namespace {

/**
 * @brief Parse an independent request and check its result.
 */
void CheckRequest(std::string wire, unsigned expected, std::string_view example) {
    Detail::HttpParser parser;
    Check(parser.Parse(wire) == expected, example);
}

}  // namespace

void TestHttp() {
    using Detail::HttpParser;
    constexpr std::string_view kHost    = "Host: localhost\r\n";
    constexpr std::string_view kRequest = "GET / HTTP/1.1\r\n";
    constexpr std::string_view kChunked =
        "POST / HTTP/1.1\r\nHost: localhost\r\nTransfer-Encoding: chunked\r\n\r\n";
    const std::string header = std::string(kRequest) + std::string(kHost);

    CheckRequest("GET / HTTP/1.0\r\n\r\n", 200, "headerless HTTP/1.0");
    CheckRequest("GET\r\n\r\n", 400, "missing request fields");
    CheckRequest("GET /\r\n\r\n", 400, "missing version");
    CheckRequest("G?T / HTTP/1.0\r\n\r\n", 400, "invalid method");
    CheckRequest(" / HTTP/1.0\r\n\r\n", 400, "empty method");
    CheckRequest("GET2~ / HTTP/1.0\r\n\r\n", 200, "allowed method characters");
    CheckRequest("GET  HTTP/1.0\r\n\r\n", 400, "empty target");
    CheckRequest("GET /\t HTTP/1.0\r\n\r\n", 400, "invalid target");
    CheckRequest("GET /\x7f HTTP/1.0\r\n\r\n", 400, "nonvisible target");
    CheckRequest("GET / HTTP/2.0\r\n\r\n", 505, "unsupported version");
    CheckRequest(std::string(kRequest) + "\r\n", 400, "missing Host");
    CheckRequest(header + "Host: other\r\n\r\n", 400, "duplicate Host");
    CheckRequest(std::string(kRequest) + "Host: \t\r\n\r\n", 400, "blank Host");
    CheckRequest(std::string(kRequest) + "Host: a,b\r\n\r\n", 400, "Host list");
    CheckRequest(header + "Broken\r\n\r\n", 400, "missing field colon");
    CheckRequest(header + "Bad Field: x\r\n\r\n", 400, "invalid field name");
    CheckRequest(header + "X-Test: x\x01\r\n\r\n", 400, "invalid field value");
    CheckRequest(header + "X-Test: x\x7f\r\n\r\n", 400, "DEL in field value");
    CheckRequest(header + "X-Test: x\ty\xff\r\n\r\n", 200, "allowed field value bytes");
    CheckRequest(header + "Content-Length: 99999999999999999999999999\r\n\r\n", 413, "overflow");
    CheckRequest(header + "Content-Length: 1048577\r\n\r\n", 413, "body size limit");
    CheckRequest(header + "Content-Length: unknown\r\n\r\n", 400, "invalid size");
    CheckRequest(header + "Content-Length: 0x\r\n\r\n", 400, "partial decimal");
    CheckRequest(header + "Content-Length: 0\r\nContent-Length: 0\r\n\r\n", 400, "duplicate size");
    CheckRequest(header + "Transfer-Encoding: gzip\r\n\r\n", 501, "unsupported coding");
    CheckRequest(
        header + "Content-Length: 0\r\nTransfer-Encoding: chunked\r\n\r\n",
        400,
        "conflicting message framing");
    CheckRequest(
        header + "Transfer-Encoding: chunked\r\nTransfer-Encoding: chunked\r\n\r\n",
        501,
        "duplicate coding");
    CheckRequest("POST / HTTP/1.0\r\nTransfer-Encoding: chunked\r\n\r\n", 400, "HTTP/1.0 coding");
    CheckRequest(header + "Expect: extension\r\n\r\n", 417, "unsupported expectation");
    CheckRequest(
        header + "Expect: 100-continue\r\nExpect: 100-continue\r\n\r\n",
        417,
        "duplicate expectation");
    CheckRequest("POST / HTTP/1.0\r\nExpect: 100-continue\r\n\r\n", 417, "HTTP/1.0 expectation");
    CheckRequest(header + "Expect: 100-continue\r\n\r\n", 200, "empty body needs no interim reply");
    CheckRequest(
        header + "Expect: 100-continue\r\nTransfer-Encoding: chunked\r\n\r\n",
        100,
        "chunked body with a pending expectation");
    CheckRequest(header + std::string(16 * 1024, 'x'), 431, "partial large headers");
    CheckRequest(
        header + "X-Test: " + std::string(16 * 1024, 'x') + "\r\n\r\n",
        431,
        "complete large headers");
    CheckRequest(std::string(kChunked) + "1\r\nxxx", 400, "chunk missing delimiter");
    CheckRequest(std::string(kChunked) + "z\r\n", 400, "invalid chunk length");
    CheckRequest(std::string(kChunked) + "1z\r\n", 400, "partial hexadecimal length");
    CheckRequest(std::string(kChunked) + "100001\r\n", 413, "chunk exceeds body limit");
    CheckRequest(std::string(kChunked) + "ffffffffffffffffffff\r\n", 413, "chunk length overflow");
    CheckRequest(std::string(kChunked) + "1;x=\x01\r\n", 400, "invalid chunk extension");
    CheckRequest(std::string(kChunked) + "0\r\nInvalid\r\n\r\n", 400, "trailer lacks colon");
    CheckRequest(std::string(kChunked) + "0\r\nBad Name: x\r\n\r\n", 400, "invalid trailer name");
    CheckRequest(
        std::string(kChunked) + "0\r\nX-Note: x\x01\r\n\r\n", 400, "invalid trailer value");
    CheckRequest(
        std::string(kChunked) + std::string(16 * 1024 + 1, '0'), 431, "partial chunk metadata");
    CheckRequest(
        std::string(kChunked) + std::string(16 * 1024, '0') + "\r\n",
        431,
        "complete chunk metadata");

    HttpParser  parser;
    std::string chunk = std::string(kChunked) + "3;v=1\r\nab";
    Check(parser.Parse(chunk) == 0 && chunk == "ab", "wait for remaining chunk bytes");
    chunk.append("c\r\n0\r\nX-Note: complete\r\n\r\n");
    Check(
        parser.Parse(chunk) == 200 && chunk.empty() && parser.request_.body_ == "abc",
        "incremental chunk, extension and trailer");

    HttpRequest request;
    request.headers_.emplace_back("connection", "keep-alive, UpGrAdE");
    Check(Detail::HasToken(request, "connection", "upgrade"), "comma-separated token");
    Check(!Detail::HasToken(request, "connection", "close"), "missing token");
    Check(!Detail::HasToken(request, "upgrade", "websocket"), "missing field");
    request.headers_.emplace_back("connection", "");
    Check(!Detail::HasToken(request, "connection", "close"), "empty field");

    constexpr std::array statusCodes{
        200U, 201U, 204U, 205U, 301U, 302U, 304U, 400U, 401U, 403U,
        404U, 405U, 413U, 417U, 426U, 431U, 500U, 501U, 505U, 599U,
    };
    for (const auto status : statusCodes) {
        auto response = HttpResponse::Text("test body", status);
        response.headers_.insert(
            response.headers_.end(),
            {
                {       "Connection", "keep-alive"},
                {   "Content-Length",         "99"},
                {"Transfer-Encoding",    "chunked"},
                {         "Bad Name",          "x"},
                {          "Genuine",     "passed"},
                {        "Bad-Value",     "a\r\nb"},
        });
        const auto wire = Detail::SerializeHttp(response, false, "HTTP/1.0");
        Check(wire.starts_with("HTTP/1.0 " + std::to_string(status) + ' '), "response status");
        Check(
            wire.find("Genuine: passed\r\n") != wire.npos && wire.find("keep-alive") == wire.npos &&
                wire.find("99\r\n") == wire.npos && wire.find("chunked") == wire.npos &&
                wire.find("Bad Name") == wire.npos && wire.find("Bad-Value") == wire.npos,
            "filter response fields");
        const bool bodyAllowed = status != 204 && status != 205 && status != 304;
        Check(wire.ends_with("test body") == bodyAllowed, "response body policy");
        Check(
            (wire.find("Content-Length: ") != wire.npos) == (bodyAllowed || status == 205),
            "response content-length policy");
        if (status == 205) {
            Check(wire.find("Content-Length: 0\r\n") != wire.npos, "reset content has zero length");
        }
    }
    Check(
        Detail::SerializeHttp(HttpResponse::Text({}, 101), true, {}).starts_with("HTTP/1.1 500 "),
        "unsupported final status");
    Check(
        Detail::SerializeHttp(HttpResponse::Text({}, 600), false, {}).starts_with("HTTP/1.1 500 "),
        "out of range final status");
}

}  // namespace XOS::Service::Tests
