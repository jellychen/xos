/**
 * @file secure-transfer-test.cc
 * @brief Exercises file and command clients against authenticated fixture servers.
 */

#include "async-callback-test.h"
#include "../../../components/net/core/error.h"
#include "../../../components/net/protocol/file-transfer/client.h"
#include "../../../components/net/protocol/smb/client.h"
#include "../../../components/net/protocol/ssh/client.h"

#include <algorithm>
#include <iostream>
#include <common/diagnostics/source-location.h>
#include <vector>

namespace Net {
namespace {

using namespace std::chrono_literals;

/**
 * @brief Stop on a failed integration assertion.
 * @param condition Assertion result.
 * @param message Failure diagnostic.
 */
void Expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Bound the wait and verify the exact Net error from a failed transfer.
 * @param pending Future expected to fail.
 * @param kind Expected network error category.
 * @param message Optional text required in the error diagnostic.
 * @param location Call site included in failure diagnostics.
 */
template <typename Result>
void ExpectError(
    std::future<Result>  pending,
    ErrorKind            kind,
    std::string_view     message  = {},
    XOS::Common::SourceLocation location = XOS::Common::SourceLocation::current()) {
    if (pending.wait_for(3s) != std::future_status::ready) {
        throw std::runtime_error(
            "secure transfer did not finish at line " + std::to_string(location.line()));
    }
    try {
        static_cast<void>(pending.get());
    } catch (const Error& error) {
        Expect(
            error.Kind() == kind && std::string_view(error.what()).find(message) != message.npos,
            error.what());
        return;
    }
    throw std::runtime_error(
        "secure transfer unexpectedly succeeded at line " + std::to_string(location.line()));
}

/**
 * @brief Verify SSH command execution and SFTP binary transfers under the same verified host key.
 * @param port Fixture SSH port.
 * @param quietPort TCP peer that accepts a connection without sending an SSH greeting.
 * @param knownHosts Fixture OpenSSH known-hosts file.
 * @param privateKey Test client's private key file.
 * @param wrongHost Known-hosts file pinning a different key for the same endpoint.
 */
void TestSsh(
    std::uint16_t port,
    std::uint16_t quietPort,
    const char*   knownHosts,
    const char*   privateKey,
    const char*   wrongHost) {
    const TransferOptions options{
        .username_ = "fixture", .known_hosts_ = knownHosts, .private_key_ = privateKey};
    const SshClient ssh(options);
    const auto      plain = ssh.Execute("127.0.0.1", "fixture", port);
    Expect(
        plain.stdout_ == "ssh output\n" && plain.stderr_ == "ssh notice\n" &&
            plain.exit_status_ == 7,
        "SSH output or exit status changed");
    const auto async = ssh.ExecuteAsync("127.0.0.1", "fixture", port).get();
    Expect(TestSupport::CallbackResult<SshResult>([&](auto callback) {
               return ssh.ExecuteWithCallback("127.0.0.1", "fixture", std::move(callback), port);
           }).exit_status_ == plain.exit_status_, "SSH callback lost the exit status");
    Expect(
        async.stdout_ == plain.stdout_ && async.exit_status_ == 7, "background SSH command failed");

    auto connectDeadline             = options;
    connectDeadline.connect_timeout_ = 200ms;
    ExpectError(
        SshClient(connectDeadline).ExecuteAsync("127.0.0.1", "fixture", quietPort),
        ErrorKind::TIMEOUT);

    auto limits     = options;
    limits.timeout_ = 500ms;
    const SshClient stalled(std::move(limits));
    ExpectError(stalled.ExecuteAsync("127.0.0.1", "stall", port), ErrorKind::TIMEOUT);
    Net::StopSource stop;
    auto             pending = ssh.ExecuteAsync("127.0.0.1", "stall", port, stop.get_token());
    Expect(pending.wait_for(200ms) == std::future_status::timeout, "stalled SSH finished early");
    stop.request_stop();
    ExpectError(std::move(pending), ErrorKind::CANCELLED);
    auto wrongKey         = options;
    wrongKey.known_hosts_ = wrongHost;
    ExpectError(
        SshClient(wrongKey).ExecuteAsync("127.0.0.1", "fixture", port), ErrorKind::TRANSPORT);
    auto badCredentials      = options;
    badCredentials.username_ = "unknown-user";
    ExpectError(
        SshClient(badCredentials).ExecuteAsync("127.0.0.1", "fixture", port), ErrorKind::TRANSPORT);
    auto small       = options;
    small.max_bytes_ = 4;
    ExpectError(
        SshClient(small).ExecuteAsync("127.0.0.1", "fixture", port), ErrorKind::RESPONSE_TOO_LARGE);
    Expect(ssh.Execute("127.0.0.1", "fixture", port).exit_status_ == 7, "SSH did not recover");

    const auto               base = "sftp://127.0.0.1:" + std::to_string(port) + "/";
    const FileTransferClient sftp(options);
    const std::string        data("sftp\0fixture", 12);
    sftp.Upload(base + "sync", data);
    sftp.UploadAsync(base + "async", data).get();
    TestSupport::CallbackResult<void>([&](auto callback) {
        return sftp.UploadWithCallback(base + "callback", data, std::move(callback));
    });
    Expect(TestSupport::CallbackResult<std::string>([&](auto callback) {
               return sftp.ListWithCallback(base, std::move(callback));
           }).find("callback") != std::string::npos, "SFTP callback upload or listing failed");
    Expect(
        sftp.Download(base + "sync") == data && sftp.DownloadAsync(base + "async").get() == data,
        "SFTP binary upload and download disagreed");
    Expect(
        sftp.List(base).find("sync") != std::string::npos &&
            sftp.ListAsync(base).get().find("async") != std::string::npos,
        "SFTP directory listing failed");
    ExpectError(sftp.DownloadAsync(base + "missing"), ErrorKind::TRANSPORT);
    ExpectError(FileTransferClient(wrongKey).DownloadAsync(base + "sync"), ErrorKind::TRANSPORT);
    ExpectError(
        FileTransferClient(badCredentials).DownloadAsync(base + "sync"), ErrorKind::TRANSPORT);
    ExpectError(
        FileTransferClient(small).DownloadAsync(base + "sync"), ErrorKind::RESPONSE_TOO_LARGE);
    auto sftpDeadline     = options;
    sftpDeadline.timeout_ = 500ms;
    ExpectError(FileTransferClient(sftpDeadline).DownloadAsync(base + "stall"), ErrorKind::TIMEOUT);
    Net::StopSource sftpStop;
    auto             stalledFile = sftp.DownloadAsync(base + "stall", sftpStop.get_token());
    Expect(
        stalledFile.wait_for(200ms) == std::future_status::timeout, "stalled SFTP finished early");
    sftpStop.request_stop();
    ExpectError(std::move(stalledFile), ErrorKind::CANCELLED);
    Expect(sftp.Download(base + "sync") == data, "SFTP did not recover after rejected operations");
}

/**
 * @brief Verify binary uploads, downloads and listings against an authenticated SMB2 share.
 * @param port Fixture SMB port.
 * @param quietPort TCP peer that accepts connections without negotiating SMB.
 */
void TestSmb(std::uint16_t port, std::uint16_t quietPort) {
    const TransferOptions options{
        .username_ = "fixture", .password_ = "fixture-password", .require_tls_ = false};
    const SmbClient   smb("127.0.0.1", "FIXTURE", options, port);
    const std::string data("smb\0fixture", 11);
    smb.Upload("sync", data);
    smb.UploadAsync("async", data).get();
    Expect(
        smb.Download("sync") == data && smb.DownloadAsync("async").get() == data,
        "SMB binary upload and download disagreed");
    std::string large(3 * 65536 + 29, '\0');
    for (std::size_t index = 0; index < large.size(); ++index) {
        large[index] = static_cast<char>((index + index / 65536) % 251);
    }
    auto exact       = options;
    exact.max_bytes_ = large.size();
    const SmbClient bounded("127.0.0.1", "FIXTURE", exact, port);
    bounded.UploadAsync("large", large).get();
    Expect(bounded.Download("large") == large, "SMB short reads or writes changed file contents");
    smb.Upload("zero", "");
    Expect(smb.DownloadAsync("zero").get().empty(), "SMB empty file gained data");

    const auto sync  = smb.List();
    const auto async = smb.ListAsync().get();
    TestSupport::CallbackResult<void>([&](auto callback) {
        return smb.UploadWithCallback("callback", data, std::move(callback));
    });
    Expect(TestSupport::CallbackResult<std::string>([&](auto callback) {
               return smb.DownloadWithCallback("callback", std::move(callback));
           }) == data, "SMB callback changed binary data");
    const auto names = TestSupport::CallbackResult<std::vector<std::string>>([&](auto callback) {
        return smb.ListWithCallback(std::move(callback));
    });
    Expect(std::find(names.begin(), names.end(), "callback") != names.end(),
           "SMB callback lost a directory entry");
    Expect(
        std::find(sync.begin(), sync.end(), "sync") != sync.end() &&
            std::find(async.begin(), async.end(), "async") != async.end(),
        "SMB directory listing failed");
    auto paged = smb.List("paged");
    Expect(
        std::count_if(paged.begin(), paged.end(),
                      [](const auto& name) { return name.starts_with("file-"); }) == 720,
        "SMB paged directory listing lost or duplicated names");
    std::sort(paged.begin(), paged.end());
    for (int index = 0; index < 720; ++index) {
        const auto name = "file-" + std::to_string(index) + "-directory-pagination";
        Expect(std::binary_search(paged.begin(), paged.end(), name), "SMB paged directory entry missing");
    }
    // Match the UTF-8 bytes independently of the compiler's execution character set.
    constexpr std::string_view unicode = "\xE5\xA4\x9A\xE9\xA1\xB5-\xF0\x9F\x93\x81";
    Expect(std::binary_search(paged.begin(), paged.end(), unicode), "SMB Unicode directory entry was lost");
    Expect(smb.List("empty").empty(), "SMB empty directory listing failed");

    ExpectError(smb.DownloadAsync("missing"), ErrorKind::TRANSPORT);
    ExpectError(smb.ListAsync("missing-directory"), ErrorKind::TRANSPORT);
    auto small       = options;
    small.max_bytes_ = 4;
    ExpectError(
        SmbClient("127.0.0.1", "FIXTURE", small, port).DownloadAsync("sync"),
        ErrorKind::RESPONSE_TOO_LARGE);
    small.max_bytes_ = 512;
    ExpectError(
        SmbClient("127.0.0.1", "FIXTURE", small, port).ListAsync("capped"),
        ErrorKind::RESPONSE_TOO_LARGE);
    auto paused     = options;
    paused.timeout_ = 700ms;
    const SmbClient slow("127.0.0.1", "FIXTURE", paused, port);
    ExpectError(slow.ListAsync("paused"), ErrorKind::TIMEOUT);
    ExpectError(slow.DownloadAsync("paused-read"), ErrorKind::TIMEOUT);
    auto denied      = options;
    denied.password_ = "rejected";
    ExpectError(SmbClient("127.0.0.1", "FIXTURE", denied, port).ListAsync(), ErrorKind::TRANSPORT);
    auto encrypted         = options;
    encrypted.require_tls_ = true;
    ExpectError(
        SmbClient("127.0.0.1", "FIXTURE", encrypted, port).ListAsync(),
        ErrorKind::TRANSPORT,
        "SMB encryption requires an SMB3 dialect");
    auto deadline             = options;
    deadline.connect_timeout_ = 200ms;
    ExpectError(
        SmbClient("127.0.0.1", "FIXTURE", deadline, quietPort).ListAsync(), ErrorKind::TIMEOUT);
    Net::StopSource stop;
    auto             pending =
        SmbClient("127.0.0.1", "FIXTURE", options, quietPort).ListAsync({}, stop.get_token());
    Expect(pending.wait_for(60ms) == std::future_status::timeout, "stalled SMB finished early");

    // Overlap live contexts through authentication, file reads and teardown.
    std::vector<std::future<std::string>> downloads;
    for (int index = 0; index < 16; ++index) {
        downloads.push_back(smb.DownloadAsync("async"));
    }
    for (auto& download : downloads) {
        Expect(download.get() == data, "concurrent SMB download failed");
    }
    stop.request_stop();
    ExpectError(std::move(pending), ErrorKind::CANCELLED);
}

/**
 * @brief Exercise the default encrypted client against an SMB3 share that requires encryption.
 * @param port Loopback port of the SMB3 fixture.
 */
void TestEncryptedSmb(std::uint16_t port) {
    const TransferOptions options{.username_ = "fixture", .password_ = "fixture-password"};
    Expect(options.require_tls_, "SMB no longer requires encryption by default");
    const SmbClient smb("127.0.0.1", "FIXTURE", options, port);

    // Cross the client's transfer chunk boundary and preserve embedded NUL bytes.
    std::string data(512 * 1024 + 17, '\0');
    for (std::size_t index = 0; index < data.size(); ++index) {
        data[index] = static_cast<char>((index + index / 65536) % 251);
    }
    smb.Upload("encrypted-sync", data);
    smb.UploadAsync("encrypted-async", data).get();
    Expect(
        smb.Download("encrypted-sync") == data &&
            smb.DownloadAsync("encrypted-async").get() == data,
        "SMB3 encrypted upload or download changed the file");
    const auto files = smb.ListAsync().get();
    Expect(
        std::find(files.begin(), files.end(), "encrypted-sync") != files.end() &&
            std::find(files.begin(), files.end(), "encrypted-async") != files.end(),
        "SMB3 encrypted directory listing omitted uploaded files");

    auto denied = options;
    denied.password_ = "rejected";
    ExpectError(SmbClient("127.0.0.1", "FIXTURE", denied, port).ListAsync(), ErrorKind::TRANSPORT);
    Expect(
        smb.Download("encrypted-async") == data,
        "SMB3 did not recover after rejected authentication");
}

}  // namespace
}  // namespace Net

/**
 * @brief Run authenticated SSH, SFTP, SMB2 or SMB3 tests against a fixture.
 * @param argc Number of arguments.
 * @param argv Protocol mode, service and silent ports, and optional SSH key paths.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    try {
        if (argc == 7 && std::string_view(argv[1]) == "ssh") {
            Net::TestSsh(
                static_cast<std::uint16_t>(std::stoi(argv[2])),
                static_cast<std::uint16_t>(std::stoi(argv[3])),
                argv[4],
                argv[5],
                argv[6]);
        } else if (argc == 4 && std::string_view(argv[1]) == "smb") {
            Net::TestSmb(
                static_cast<std::uint16_t>(std::stoi(argv[2])),
                static_cast<std::uint16_t>(std::stoi(argv[3])));
        } else if (argc == 3 && std::string_view(argv[1]) == "smb3") {
            Net::TestEncryptedSmb(static_cast<std::uint16_t>(std::stoi(argv[2])));
        } else {
            return 2;
        }
        std::cout << "Net authenticated transfer tests passed (" << argv[1] << ")\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
