#import <Foundation/Foundation.h>
#import <Security/Security.h>

#include "core/completion.h"
#include "protocol/http/client.h"
#include "protocol/http/completion.h"
#include "protocol/http/downloader.h"
#include "protocol/http/fields.h"
#include "core/callback-pool.h"
#include "core/payload-reservation.h"
#include "common/files/atomic-file-writer.h"
#include "common/files/util.h"

#include <algorithm>
#include <charconv>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <variant>

namespace Net::Detail {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constinit PayloadBudget receiveBudget(128 * 1024 * 1024);
constinit PayloadBudget requestBudget(128 * 1024 * 1024);
constinit PayloadBudget downloadSlots(8192);

NSString* MethodName(Method method) {
    switch (method) {
        case Method::GET:     return @"GET";
        case Method::HEAD:    return @"HEAD";
        case Method::POST:    return @"POST";
        case Method::PUT:     return @"PUT";
        case Method::PATCH:   return @"PATCH";
        case Method::Delete:  return @"DELETE";
        case Method::OPTIONS: return @"OPTIONS";
    }
    throw Error(ErrorKind::INVALID_REQUEST, "Unknown HTTP method");
}

NSString* NativeString(std::string_view value) {
    if (value.empty()) {
        return @"";
    }
    NSString* result = [[NSString alloc] initWithBytes:value.data()
                                               length:value.size()
                                             encoding:NSUTF8StringEncoding];
    if (!result) {
        throw Error(ErrorKind::INVALID_REQUEST, "HTTP text must be UTF-8");
    }
    return result;
}

std::string Text(NSString* value) {
    const auto* bytes = value.UTF8String;
    return bytes ? std::string(bytes, [value lengthOfBytesUsingEncoding:NSUTF8StringEncoding])
                 : std::string{};
}

bool IsHttps(NSURL* url) {
    return [url.scheme.lowercaseString isEqualToString:@"https"];
}

bool IsHttpUrl(NSURL* url) {
    return url.host.length && !url.user && !url.password &&
        (IsHttps(url) || [url.scheme.lowercaseString isEqualToString:@"http"]);
}

bool SameOrigin(NSURL* first, NSURL* second) {
    const auto port = [](NSURL* url) {
        return url.port ? url.port.integerValue : (IsHttps(url) ? 443 : 80);
    };
    return IsHttps(first) == IsHttps(second) && port(first) == port(second) &&
        [first.host.lowercaseString isEqualToString:second.host.lowercaseString];
}

NSURL* BuildUrl(const std::string& base, std::string_view url, const QueryParams& params = {}) {
    if (std::ranges::any_of(url, [](unsigned char c) { return c <= 0x20 || c == 0x7f; })) {
        throw Error(ErrorKind::INVALID_REQUEST, "Invalid HTTP URL character");
    }
    const auto separator = url.find_first_of(":/?#");
    std::string target;
    if (separator != std::string_view::npos && url[separator] == ':') {
        target = url;
    } else if (!base.empty() && url.starts_with("//")) {
        target = base.substr(0, base.find(':') + 1);
        target.append(url);
    } else if (!base.empty()) {
        target = base;
        target.append(url.starts_with('/') ? url.substr(1) : url);
    }
    NSURLComponents* components = [NSURLComponents componentsWithString:NativeString(target)];
    NSURL* result = components.URL;
    if (!IsHttpUrl(result)) {
        throw Error(ErrorKind::INVALID_REQUEST, "Expected an absolute HTTP or HTTPS URL");
    }
    if (!params.empty()) {
        // Encode literal delimiters and '+' independently of Foundation's form interpretation.
        NSCharacterSet* unreserved = [NSCharacterSet characterSetWithCharactersInString:
            @"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~"];
        NSMutableString* query = [NSMutableString stringWithString:components.percentEncodedQuery ?: @""];
        for (const auto& [name, value] : params) {
            if (query.length && ![query hasSuffix:@"&"]) {
                [query appendString:@"&"];
            }
            [query appendFormat:@"%@=%@",
                [NativeString(name) stringByAddingPercentEncodingWithAllowedCharacters:unreserved],
                [NativeString(value) stringByAddingPercentEncodingWithAllowedCharacters:unreserved]];
        }
        components.percentEncodedQuery = query;
    }
    components.fragment = nil;
    return components.URL;
}

std::chrono::milliseconds ValidateTimeout(std::chrono::milliseconds timeout) {
    if (timeout <= 0ms || timeout > std::chrono::days(7)) {
        throw Error(ErrorKind::INVALID_REQUEST, "HTTP timeout must be positive and at most seven days");
    }
    return timeout;
}

void CheckFile(std::error_code error, const char* operation) {
    if (error) {
        throw Error(ErrorKind::FILE_STORAGE, std::string(operation) + ": " + error.message(), error);
    }
}

NSArray* ReadAnchors(const std::filesystem::path& path) {
    if (path.empty()) {
        return nil;
    }
    auto contents = XOS::Common::ReadFile(path, 4 * 1024 * 1024);
    if (!contents) {
        CheckFile(contents.GetError(), "Read HTTP CA bundle");
    }
    const auto& bytes = contents.GetValue();
    std::string_view pem(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    constexpr std::string_view begin = "-----BEGIN CERTIFICATE-----";
    constexpr std::string_view end = "-----END CERTIFICATE-----";
    NSMutableArray* anchors = [NSMutableArray array];
    for (auto start = pem.find(begin); start != std::string_view::npos; start = pem.find(begin)) {
        pem.remove_prefix(start + begin.size());
        const auto finish = pem.find(end);
        if (finish == std::string_view::npos) {
            throw Error(ErrorKind::INVALID_REQUEST, "Incomplete PEM certificate in HTTP CA bundle");
        }
        std::string encoded(pem.substr(0, finish));
        std::erase_if(encoded, [](char c) { return c == '\r' || c == '\n' || c == ' ' || c == '\t'; });
        NSData* der = [[NSData alloc] initWithBase64EncodedString:NativeString(encoded) options:0];
        if (!der.length) {
            throw Error(ErrorKind::INVALID_REQUEST, "Invalid PEM certificate in HTTP CA bundle");
        }
        SecCertificateRef cert = SecCertificateCreateWithData(nullptr, (__bridge CFDataRef)der);
        if (!cert) {
            throw Error(ErrorKind::INVALID_REQUEST, "Invalid certificate in HTTP CA bundle");
        }
        [anchors addObject:CFBridgingRelease(cert)];
        pem.remove_prefix(finish + end.size());
    }
    if (anchors.count == 0) {
        throw Error(ErrorKind::INVALID_REQUEST, "HTTP CA bundle contains no certificates");
    }
    return anchors;
}

struct CancelTask {
    __weak NSURLSessionTask* task;

    void operator()() const noexcept { [task cancel]; }
};

struct HttpOperation final {
    using ResultHandler = std::function<void(Response, std::exception_ptr)>;
    using Completion = std::variant<Detail::Completion<Response>, Detail::Completion<void>,
                                    std::shared_ptr<HttpCompletion>, ResultHandler>;

    std::filesystem::path destination;
    Completion completion;
    Net::StopToken stop;
    Clock::time_point deadline;
    std::size_t body_limit;
    std::size_t header_budget;
    bool follow_redirects;
    bool cross_origin;
    bool throw_on_http_error;
    Method method;
    std::size_t request_body_bytes;
    NSURLSessionDataTask* task = nil;
    bool active = false;
    std::optional<Net::StopCallback<CancelTask>> cancellation;
    dispatch_source_t timer = nullptr;
    PayloadReservation slot{downloadSlots};
    PayloadReservation request{requestBudget};
    PayloadReservation receive{receiveBudget};
    std::optional<XOS::Common::AtomicFileWriter> writer;
    Response response;
    std::exception_ptr failure;
    std::size_t bytes = 0;
    std::optional<std::size_t> expected_size;
    unsigned int redirects = 0;

    void CheckDeadline() const {
        if (stop.stop_requested()) {
            throw Error(ErrorKind::CANCELLED, "HTTP request cancelled");
        }
        if (Clock::now() >= deadline) {
            throw Error(ErrorKind::TIMEOUT, "HTTP request deadline expired");
        }
    }

    void StartDeadline() {
        timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
                                       dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
        __weak NSURLSessionDataTask* weakTask = task;
        dispatch_source_set_event_handler(timer, ^{ [weakTask cancel]; });
        const auto remaining = std::chrono::ceil<std::chrono::nanoseconds>(deadline - Clock::now());
        dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW, std::max(0ns, remaining).count()),
                                  DISPATCH_TIME_FOREVER, 0);
        dispatch_activate(timer);
        cancellation.emplace(stop, CancelTask{task});
    }

    void ChargeHeader(std::size_t size) {
        if (size > header_budget) {
            throw Error(ErrorKind::RESPONSE_TOO_LARGE, "HTTP response exceeded its header byte limit");
        }
        header_budget -= size;
    }

    void Reserve(std::size_t size) {
        if (!receive.TryAdd(size)) {
            throw Error(ErrorKind::BACKPRESSURE, "HTTP receive payload budget is full");
        }
    }

    void ReserveRequest(std::size_t size) {
        if (!request.TryAdd(size)) {
            throw Error(ErrorKind::BACKPRESSURE, "HTTP request payload budget is full");
        }
    }

    void ReadHeaders(NSHTTPURLResponse* source, bool retain) {
        ChargeHeader(16);  // Allow for the status line and header terminator.
        NSDictionary* fields = source.allHeaderFields;
        for (NSString* name in fields) {
            auto key = Text(name);
            auto value = Text(fields[name]);
            ChargeHeader(key.size() + value.size() + 4);
            if (retain) {
                Reserve(sizeof(Headers::value_type) + key.size() + value.size());
                response.headers_.emplace_back(std::move(key), std::move(value));
            }
        }
    }

    XOS::Common::AtomicFileWriter& Writer() {
        if (!writer) {
            auto opened = XOS::Common::AtomicFileWriter::Open(destination);
            if (!opened) {
                CheckFile(opened.GetError(), "Open HTTP download staging file");
            }
            writer.emplace(std::move(opened).GetValue());
        }
        return *writer;
    }

    bool AcceptedStatus() const {
        return response.status_ >= 200 && response.status_ < 300 &&
            (destination.empty() || response.status_ != 206);
    }

    void Append(NSData* data) {
        CheckDeadline();
        if (!destination.empty() && !AcceptedStatus()) {
            return;
        }
        const auto length = data.length;
        if (length > body_limit - bytes) {
            throw Error(ErrorKind::RESPONSE_TOO_LARGE, "HTTP response exceeded its body byte limit");
        }
        if (length) {
            if (destination.empty()) {
                Reserve(length);
                response.body_.append(static_cast<const char*>(data.bytes), length);
            } else {
                CheckFile(Writer().Write({static_cast<const std::uint8_t*>(data.bytes), length}),
                          "Write HTTP download");
            }
            bytes += length;
        }
    }

    void Publish(NSError* error) {
        // A delayed delegate completion must preserve an error already seen during the transfer.
        if (failure && !stop.stop_requested()) {
            std::rethrow_exception(failure);
        }
        CheckDeadline();
        if (error) {
            const auto kind = [error.domain isEqualToString:NSURLErrorDomain] &&
                error.code == NSURLErrorTimedOut ? ErrorKind::TIMEOUT : ErrorKind::TRANSPORT;
            throw Error(
                kind, "URLSession HTTP request failed (" + Text(error.domain) + " " +
                          std::to_string(error.code) + ")");
        }
        if (!AcceptedStatus() && throw_on_http_error) {
            auto message = "HTTP request returned " + std::to_string(response.status_);
            throw Error(ErrorKind::HTTP, message, 0, std::move(response));
        }
        if (expected_size && bytes != *expected_size) {
            throw Error(ErrorKind::TRANSPORT, "Incomplete HTTP download");
        }
        if (destination.empty()) {
            receive.Reset();
            if (auto* callbacks = std::get_if<std::shared_ptr<HttpCompletion>>(&completion)) {
                (*callbacks)->Complete(std::move(response));
            } else if (auto* handler = std::get_if<ResultHandler>(&completion)) {
                (*handler)(std::move(response), {});
            } else {
                std::get<Detail::Completion<Response>>(completion).set_value(std::move(response));
            }
            return;
        }
        auto& staged = Writer();
        CheckFile(staged.Flush(), "Sync HTTP download");
        CheckDeadline();
        CheckFile(staged.Publish(), "Publish HTTP download");
        writer.reset();
        receive.Reset();
        std::get<Detail::Completion<void>>(completion).set_value();
    }

    void Complete(NSError* error) {
        dispatch_source_cancel(timer);
        request.Reset();
        try {
            Publish(error);
        } catch (...) {
            writer.reset();
            receive.Reset();
            if (auto* callbacks = std::get_if<std::shared_ptr<HttpCompletion>>(&completion)) {
                (*callbacks)->Fail(std::current_exception());
            } else if (auto* handler = std::get_if<ResultHandler>(&completion)) {
                (*handler)({}, std::current_exception());
            } else if (auto* memory = std::get_if<Detail::Completion<Response>>(&completion)) {
                memory->set_exception(std::current_exception());
            } else {
                std::get<Detail::Completion<void>>(completion).set_exception(std::current_exception());
            }
        }
    }
};

}  // namespace
}  // namespace Net::Detail

@interface NXRNetHttpDelegate : NSObject<NSURLSessionDataDelegate> {
@public
    std::mutex mutex;
    std::condition_variable drained;
    std::unordered_map<NSUInteger, std::unique_ptr<Net::Detail::HttpOperation>> downloads;
    std::deque<NSUInteger> pending;
    std::size_t active;
    std::size_t concurrentLimit;
    std::size_t pendingBodyBytes;
    bool finishing;
    NSArray* anchors;
}
- (Net::Detail::HttpOperation*)downloadFor:(NSURLSessionTask*)task;
@end

@implementation NXRNetHttpDelegate

- (void)URLSession:(NSURLSession*)session didReceiveChallenge:(NSURLAuthenticationChallenge*)challenge
    completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition, NSURLCredential*))completion {
    NSURLProtectionSpace* space = challenge.protectionSpace;
    if (!anchors || ![space.authenticationMethod isEqualToString:NSURLAuthenticationMethodServerTrust]) {
        completion(NSURLSessionAuthChallengePerformDefaultHandling, nil);
        return;
    }
    // Keep URLSession's TLS policy, including the host name, and replace only the trust roots.
    SecTrustRef trust = space.serverTrust;
    if (trust && SecTrustSetAnchorCertificates(trust, (__bridge CFArrayRef)anchors) == errSecSuccess &&
        SecTrustSetAnchorCertificatesOnly(trust, true) == errSecSuccess &&
        SecTrustEvaluateWithError(trust, nullptr)) {
        completion(NSURLSessionAuthChallengeUseCredential, [NSURLCredential credentialForTrust:trust]);
    } else {
        completion(NSURLSessionAuthChallengeCancelAuthenticationChallenge, nil);
    }
}

- (Net::Detail::HttpOperation*)downloadFor:(NSURLSessionTask*)task {
    std::lock_guard lock(mutex);
    const auto entry = downloads.find(task.taskIdentifier);
    // Delegate callbacks run serially. Only a completion callback removes registered tasks.
    return entry == downloads.end() ? nullptr : entry->second.get();
}

- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task
    willPerformHTTPRedirection:(NSHTTPURLResponse*)response newRequest:(NSURLRequest*)request
    completionHandler:(void (^)(NSURLRequest*))completion {
    auto* download = [self downloadFor:task];
    NSURLRequest* approved = nil;
    if (download && !download->failure && download->follow_redirects) {
        try {
            download->CheckDeadline();
            const bool sameOrigin = Net::Detail::SameOrigin(response.URL, request.URL);
            if (++download->redirects > 20) {
                throw Net::Error(Net::ErrorKind::TRANSPORT, "Too many HTTP redirects");
            }
            if (!Net::Detail::IsHttpUrl(request.URL) ||
                (Net::Detail::IsHttps(response.URL) && !Net::Detail::IsHttps(request.URL)) ||
                (!sameOrigin && !download->cross_origin)) {
                throw Net::Error(Net::ErrorKind::TRANSPORT, "HTTP redirect targets a disallowed URL");
            }
            download->ReadHeaders(response, false);
            if (sameOrigin) {
                approved = request;
            } else {
                NSString* method = request.HTTPMethod;
                if (request.HTTPBody.length || request.HTTPBodyStream ||
                    (download->request_body_bytes &&
                     [method isEqualToString:Net::Detail::MethodName(download->method)])) {
                    throw Net::Error(Net::ErrorKind::TRANSPORT, "HTTP redirect would forward an upload to another origin");
                }
                // Rebuild the request without caller headers or credentials.
                auto* redirected = [NSMutableURLRequest requestWithURL:request.URL
                                                           cachePolicy:request.cachePolicy
                                                       timeoutInterval:request.timeoutInterval];
                redirected.HTTPMethod = method;
                approved = redirected;
            }
        } catch (...) {
            download->failure = std::current_exception();
            [task cancel];
        }
    }
    completion(approved);
}

- (void)URLSession:(NSURLSession*)session dataTask:(NSURLSessionDataTask*)task
    didReceiveResponse:(NSURLResponse*)incoming
    completionHandler:(void (^)(NSURLSessionResponseDisposition))completion {
    auto* download = [self downloadFor:task];
    if (download && !download->failure) {
        try {
            download->CheckDeadline();
            if (![incoming isKindOfClass:NSHTTPURLResponse.class]) {
                throw Net::Error(Net::ErrorKind::TRANSPORT, "Expected an HTTP response");
            }
            NSHTTPURLResponse* response = (NSHTTPURLResponse*)incoming;
            if (download->response.status_) {
                throw Net::Error(Net::ErrorKind::TRANSPORT, "New HTTP response after download started");
            }
            download->response.status_ = response.statusCode;
            download->response.url_ = Net::Detail::Text(response.URL.absoluteString);
            download->Reserve(download->response.url_.size());
            download->ReadHeaders(response, true);
            const auto length = download->response.Header("Content-Length");
            if (![task.currentRequest.HTTPMethod isEqualToString:@"HEAD"] &&
                response.statusCode != 204 && response.statusCode != 304 &&
                !length.empty() && download->response.Header("Content-Encoding").empty() &&
                download->response.Header("Transfer-Encoding").empty()) {
                std::size_t expected{};
                const auto [end, error] = std::from_chars(length.data(), length.data() + length.size(), expected);
                if (error == std::errc{} && end == length.data() + length.size()) {
                    download->expected_size = expected;
                }
            }
            completion(NSURLSessionResponseAllow);
            return;
        } catch (...) {
            download->failure = std::current_exception();
        }
    }
    completion(NSURLSessionResponseCancel);
}

- (void)URLSession:(NSURLSession*)session dataTask:(NSURLSessionDataTask*)task
    didReceiveData:(NSData*)data {
    if (auto* download = [self downloadFor:task]; download && !download->failure) {
        try {
            download->Append(data);
        } catch (...) {
            download->failure = std::current_exception();
            [task cancel];
        }
    }
}

- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task didCompleteWithError:(NSError*)error {
    std::unique_ptr<Net::Detail::HttpOperation> finished;
    {
        std::lock_guard lock(mutex);
        auto entry = downloads.extract(task.taskIdentifier);
        if (entry.empty()) {
            return;
        }
        finished = std::move(entry.mapped());
        finishing = true;
        if (finished->active) {
            --active;
        } else {
            std::erase(pending, task.taskIdentifier);
            pendingBodyBytes -= finished->request_body_bytes;
        }
        if (active < concurrentLimit && !pending.empty()) {
            auto& next = *downloads.at(pending.front());
            pending.pop_front();
            pendingBodyBytes -= next.request_body_bytes;
            next.active = true;
            ++active;
            [next.task resume];
        }
    }
    finished->Complete(error);
    finished.reset();
    {
        std::lock_guard lock(mutex);
        finishing = false;
    }
    drained.notify_all();
}
@end

namespace Net {

namespace {

class NativeHttpSession {
public:
    explicit NativeHttpSession(ClientOptions options) : options_(std::move(options)) {
        if (!options_.cookie_file_.empty()) {
            throw Error(ErrorKind::INVALID_REQUEST, "URLSession HTTP sessions use in-memory cookies");
        }
        if (!options_.max_concurrent_requests_ || !options_.max_pending_operations_ ||
            !options_.max_response_header_bytes_) {
            throw Error(ErrorKind::INVALID_REQUEST, "HTTP concurrency, queue and header limits must be positive");
        }
        Detail::ValidateTimeout(options_.timeout_);
        Detail::ValidateTimeout(options_.connect_timeout_);
        @autoreleasepool {
            if (!options_.base_url_.empty()) {
                if (options_.base_url_.find_first_of("?#") != std::string::npos) {
                    throw Error(ErrorKind::INVALID_REQUEST, "The base URL cannot contain a query or fragment");
                }
                options_.base_url_ = Detail::Text(Detail::BuildUrl({}, options_.base_url_).absoluteString);
                if (!options_.base_url_.ends_with('/')) {
                    options_.base_url_ += '/';
                }
            }
            delegate_ = [NXRNetHttpDelegate new];
            delegate_->concurrentLimit = options_.max_concurrent_requests_;
            delegate_->anchors = Detail::ReadAnchors(options_.ca_file_);
            NSURLSessionConfiguration* config = [NSURLSessionConfiguration ephemeralSessionConfiguration];
            config.URLCache = nil;
            config.URLCredentialStorage = nil;
            config.TLSMinimumSupportedProtocolVersion = tls_protocol_version_TLSv12;
            config.timeoutIntervalForResource = std::chrono::duration<double>(std::chrono::days(7)).count();
            NSOperationQueue* queue = [NSOperationQueue new];
            queue.maxConcurrentOperationCount = 1;
            session_ = [NSURLSession sessionWithConfiguration:config delegate:delegate_ delegateQueue:queue];
        }
    }

    ~NativeHttpSession() {
        std::unique_lock lock(delegate_->mutex);
        delegate_->drained.wait(lock, [&] { return delegate_->downloads.empty() && !delegate_->finishing; });
        lock.unlock();
        @autoreleasepool {
            [session_ finishTasksAndInvalidate];
        }
    }

    template <typename T>
    std::future<T> Submit(Method method, std::string_view url, std::string_view body,
                          const RequestOptions& options, const std::filesystem::path* destination = nullptr,
                          bool download = false) {
        try {
            return Detail::SubmitFuture<T>([&](auto completion) {
                SubmitOperation(method, url, body, options, std::move(completion), destination, download);
            });
        } catch (...) {
            std::promise<T> rejected;
            auto future = rejected.get_future();
            rejected.set_exception(std::current_exception());
            return future;
        }
    }

    /**
     * @brief Submit a request with either a promise or callback result endpoint.
     */
    void SubmitOperation(
        Method method, std::string_view url, std::string_view body, const RequestOptions& options,
        Detail::HttpOperation::Completion completion,
        const std::filesystem::path* destination = nullptr, bool download = false) {
        @autoreleasepool {
            auto [request, operation] = Prepare(
                method, url, body, options, std::move(completion), destination, download);
            Enqueue(request, std::move(operation));
        }
    }

    std::future<void> SubmitWithCallbacks(Method method, std::string_view url, std::string_view body,
                                          const RequestOptions& options, RequestCallbacks callbacks) {
        auto completion = std::make_shared<Detail::HttpCompletion>(std::move(callbacks));
        auto future = completion->GetFuture();
        @autoreleasepool {
            try {
                auto [request, operation] = Prepare(method, url, body, options, completion, nullptr, false);
                Enqueue(request, std::move(operation));
            } catch (...) {
                completion->Fail(std::current_exception());
            }
        }
        return future;
    }

    void SubmitHead(std::string_view url, const RequestOptions& options,
                    Detail::HttpOperation::ResultHandler handler) {
        @autoreleasepool {
            auto [request, operation] = Prepare(Method::HEAD, url, {}, options, std::move(handler), nullptr, false);
            Enqueue(request, std::move(operation));
        }
    }

private:
    std::pair<NSURLRequest*, std::unique_ptr<Detail::HttpOperation>> Prepare(
        Method method, std::string_view url, std::string_view body, const RequestOptions& options,
        Detail::HttpOperation::Completion completion, const std::filesystem::path* destination,
        bool download) {
        const auto timeout = Detail::ValidateTimeout(options.timeout_.value_or(options_.timeout_));
        auto operation = std::make_unique<Detail::HttpOperation>(
            std::filesystem::path{}, std::move(completion), options.stop_token_,
            Detail::Clock::now() + timeout,
            options.max_response_body_bytes_.value_or(options_.max_response_body_bytes_),
            options_.max_response_header_bytes_,
            options.follow_redirects_.value_or(options_.follow_redirects_),
            options.allow_cross_origin_redirects_.value_or(options_.allow_cross_origin_redirects_),
            download || options.throw_on_http_error_.value_or(options_.throw_on_http_error_),
            method, body.size());
        operation->CheckDeadline();
        if (!operation->slot.TryAdd(1)) {
            throw Error(ErrorKind::BACKPRESSURE, "HTTP request admission limit reached");
        }
        if (body.size() > options_.max_request_body_bytes_ ||
            ((method == Method::GET || method == Method::HEAD) && !body.empty())) {
            throw Error(ErrorKind::INVALID_REQUEST, "HTTP request body exceeds the byte or method limit");
        }
        if (destination) {
            const auto name = destination->filename();
            if (!XOS::Common::IsValidFilePath(*destination) || name.empty() || name == "." || name == "..") {
                throw Error(ErrorKind::INVALID_REQUEST, "Invalid HTTP download destination");
            }
            std::error_code error;
            operation->destination = std::filesystem::absolute(*destination, error);
            Detail::CheckFile(error, "Resolve HTTP download destination");
        }

        operation->ReserveRequest(body.size());
        operation->ReserveRequest(url.size());
        for (const auto& [name, value] : options.params_) {
            operation->ReserveRequest(sizeof(QueryParams::value_type));
            operation->ReserveRequest(name.size());
            operation->ReserveRequest(value.size());
        }
        const auto address = Detail::BuildUrl(options_.base_url_, url, options.params_);
        NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:address];
        request.HTTPMethod = Detail::MethodName(method);
        if (!body.empty()) {
            request.HTTPBody = [NSData dataWithBytes:body.data() length:body.size()];
        }
        request.timeoutInterval = std::chrono::duration<double>(std::min(timeout, options_.connect_timeout_)).count();
        const auto append = [request](const auto& name, const auto& value) {
            Detail::ValidateHeader(name, value);
            [request addValue:Detail::NativeString(value) forHTTPHeaderField:Detail::NativeString(name)];
        };
        for (const auto& [name, value] : options_.headers_) {
            if (Detail::FindHeader(options.headers_, name) == options.headers_.end()) {
                append(name, value);
            }
        }
        for (const auto& [name, value] : options.headers_) {
            operation->ReserveRequest(sizeof(Headers::value_type));
            operation->ReserveRequest(name.size());
            operation->ReserveRequest(value.size());
            append(name, value);
        }
        return {request, std::move(operation)};
    }

    void Enqueue(NSURLRequest* request, std::unique_ptr<Detail::HttpOperation> download) {
        std::lock_guard lock(delegate_->mutex);
        const bool start = delegate_->active < delegate_->concurrentLimit;
        if (!start && (delegate_->pending.size() >= options_.max_pending_operations_ ||
                       download->request_body_bytes >
                           options_.max_pending_request_body_bytes_ - delegate_->pendingBodyBytes)) {
            throw Error(ErrorKind::BACKPRESSURE, "HTTP request queue reached its configured limit");
        }
        NSURLSessionDataTask* task = [session_ dataTaskWithRequest:request];
        download->task = task;
        const auto id = task.taskIdentifier;
        try {
            if (!start) {
                delegate_->pending.push_back(id);
            }
            delegate_->downloads.try_emplace(id, std::move(download));
        } catch (...) {
            std::erase(delegate_->pending, id);
            [task cancel];
            throw;
        }
        auto& queued = *delegate_->downloads.at(id);
        queued.StartDeadline();
        if (start) {
            queued.active = true;
            ++delegate_->active;
            [task resume];
        } else {
            delegate_->pendingBodyBytes += queued.request_body_bytes;
        }
    }

    ClientOptions options_;
    NXRNetHttpDelegate* delegate_ = nil;
    NSURLSession* session_ = nil;
};

}  // namespace

class HttpDownloader::Impl final : public NativeHttpSession {
public:
    using NativeHttpSession::NativeHttpSession;
};

class Client::Impl final : public NativeHttpSession {
public:
    using NativeHttpSession::NativeHttpSession;
};

Client::Client(ClientOptions options) : impl_(std::make_shared<Impl>(std::move(options))) {
    // Keep the dispatcher alive while static clients drain at process exit.
    Detail::CallbackPool::Http();
}

Client::~Client() = default;

std::future<Response> Client::RequestAsync(
    Method method, std::string_view url, std::string_view body, RequestOptions options) {
    return impl_->Submit<Response>(method, url, body, options);
}

void Client::HeadWithHandler(std::string_view url, RequestOptions options,
                             std::function<void(Response, std::exception_ptr)> handler) {
    impl_->SubmitHead(url, options, std::move(handler));
}

std::future<void> Client::RequestWithCallbacks(
    Method method, std::string_view url, RequestCallbacks callbacks,
    std::string_view body, RequestOptions options) {
    return impl_->SubmitWithCallbacks(method, url, body, options, std::move(callbacks));
}

HttpDownloader::HttpDownloader(ClientOptions options)
    : impl_(std::make_unique<Impl>(std::move(options))) {}

HttpDownloader::~HttpDownloader() = default;

std::future<Response> HttpDownloader::DownloadToMemoryAsync(
    std::string_view url, RequestOptions options) {
    return impl_->Submit<Response>(Method::GET, url, {}, options, nullptr, true);
}

std::future<void> HttpDownloader::DownloadToFileAsync(
    std::string_view url, const std::filesystem::path& destination, RequestOptions options) {
    return impl_->Submit<void>(Method::GET, url, {}, options, &destination, true);
}

/**
 * @brief Dispatch the response or the original URLSession error.
 */
std::future<void> Client::RequestWithCallback(
    Method method, std::string_view url, AsyncCallback<Response> callback,
    std::string_view body, RequestOptions options) {
    return Detail::SubmitCallback<Response>(std::move(callback), [&](auto completion) {
        impl_->SubmitOperation(method, url, body, options, std::move(completion));
    });
}

/**
 * @brief Dispatch an owned in-memory download or its original error.
 */
std::future<void> HttpDownloader::DownloadToMemoryWithCallback(
    std::string_view url, AsyncCallback<Response> callback, RequestOptions options) {
    return Detail::SubmitCallback<Response>(std::move(callback), [&](auto completion) {
        impl_->SubmitOperation(Method::GET, url, {}, options, std::move(completion), nullptr, true);
    });
}

/**
 * @brief Dispatch completion once the local file download is settled.
 */
std::future<void> HttpDownloader::DownloadToFileWithCallback(
    std::string_view url, const std::filesystem::path& destination,
    AsyncCallback<void> callback, RequestOptions options) {
    return Detail::SubmitCallback<void>(std::move(callback), [&](auto completion) {
        impl_->SubmitOperation(Method::GET, url, {}, options, std::move(completion), &destination, true);
    });
}

}  // namespace Net
