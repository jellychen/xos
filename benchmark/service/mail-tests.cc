/**
 * @file mail-tests.cc
 * @brief Checks SMTP transactions and mailbox commands at their buffering boundaries.
 */

#include "protocol-tests.h"

#include "../../components/service/protocol/mailbox/mailbox.h"
#include "../../components/service/protocol/smtp/smtp.h"

namespace XOS::Service::Tests {
namespace {

using namespace std::string_view_literals;

/**
 * @brief Drive SMTP commands, including failures that must preserve session state.
 */
void TestSmtp() {
    Detail::SmtpState            state;
    std::string                  input;
    std::string                  output;
    unsigned                     deliveries = 0;
    const EventLoop::MailHandler deliver    = [&](const MailMessage& message) {
        Check(message.sender_ == "\"last\\\" name\"@example.test", "quoted sender");
        Check(message.recipients_.size() == 1, "rejected recipient not added");
        Check(message.data_ == ".body\r\n", "SMTP unstuffing");
        ++deliveries;
        return false;
    };
    const EventLoop::RecipientFilter accept = [](std::string_view address) {
        return address == "ok@example.test";
    };
    const auto send = [&](std::string_view line, std::string_view reply, bool close = false) {
        input.append(line);
        output.clear();
        Check(Detail::ProcessSmtp(state, input, output, deliver, accept) == close, line);
        Check(output.starts_with(reply) && (!reply.empty() || output.empty()), line);
    };
    send("MAIL FROM:<a>\r\n", "503 ");
    send("HELO\r\n", "501 ");
    send("HELO two words\r\n", "501 ");
    send("HELO \x80\r\n", "501 ");
    send("HE", "");
    Check(input == "HE", "buffer partial SMTP command");
    send("LO localhost\r\n", "250 localhost");
    send("MAIL TO:<a>\r\n", "501 ");
    send("MAIL FROM:   \r\n", "501 ");
    send("MAIL FROM: a\r\n", "501 ");
    send("MAIL FROM:<a b>\r\n", "501 ");
    send("MAIL FROM:<a\x01>\r\n", "501 ");
    send("MAIL FROM:<a\x80>\r\n", "501 ");
    send("MAIL FROM:<a<b>\r\n", "501 ");
    send("MAIL FROM:<a\r\n", "501 ");
    send("MAIL FROM:<" + std::string(255, 'x') + ">\r\n", "501 ");
    send("MAIL FROM:<a>SIZE=1\r\n", "501 ");
    send("MAIL FROM:<a> OTHER=2\r\n", "555 ");
    send("MAIL FROM:<a> SIZE=10485761\r\n", "552 ");
    send("MAIL FROM:<a> SIZE=99999999999999999999999999\r\n", "552 ");
    send("MAIL FROM:<a> SIZE=1x\r\n", "501 ");
    send("MAIL FROM:<a> SIZE=invalid\r\n", "501 ");
    send("MAIL FROM:<>\r\n", "250 ");
    send("MAIL FROM:<a>\r\n", "503 ");
    send("DATA\r\n", "503 ");
    send("RCPT TO:<>\r\n", "501 ");
    send("RCPT TO:<ok@example.test> UNUSUAL=1\r\n", "555 ");
    send("RCPT TO:<missing@example.test>\r\n", "550 ");
    state.message_.recipients_.assign(100, "ok@example.test");
    send("RCPT TO:<ok@example.test>\r\n", "452 ");
    send("RSET\r\n", "250 ");
    send("MAIL FROM:<\"last\\\" name\"@example.test> SIZE=10 BODY=8BITMIME\r\n", "250 ");
    send("RCPT TO:<ok@example.test>\r\n", "250 ");
    send("DATA extra\r\n", "503 ");
    send("DATA\r\n", "354 ");
    send("..bo", "");
    send("dy\r\n.\r\n", "550 Delivery rejected");
    Check(deliveries == 1 && !state.data_, "failed delivery resets envelope");
    send("VRFY someone\r\n", "502 ");
    send(std::string(511, 'x') + "\r\n", "500 ");
    send(std::string(512, 'x'), "500 ", true);
    Check(input.empty(), "SMTP clears overlong partial command");

    for (const auto& message :
         {std::string(999, 'x') + "\r\n", std::string(1000, 'x') + "\r", std::string(1000, 'x')}) {
        send("MAIL FROM:<a> BODY=7BIT\r\n", "250 ");
        send("RCPT TO:<ok@example.test>\r\n", "250 ");
        send("DATA\r\n", "354 ");
        send(message, "");
        if (!message.ends_with("\r\n")) {
            if (message.ends_with('\r')) {
                send("\n", "");
            } else {
                send("continued", "");
                send("\r\n", "");
            }
        }
        send("still rejected\r\n.\r\n", "552 ");
    }
    send("MAIL FROM:<a>\r\nRCPT TO:<ok@example.test>\r\nDATA\r\n", "250 ");
    state.message_.data_.assign(10 * 1024 * 1024, 'x');
    send("one byte too many\r\n.\r\n", "552 ");
    Check(deliveries == 1, "oversized SMTP message not delivered");
    send("QUIT\r\n", "221 ", true);

    Detail::SmtpState unfiltered;
    std::string       pipelined = "EHLO localhost\r\nMAIL FROM:<>\r\nRCPT TO:<a>\r\nDATA\r\n.\r\n";
    std::string       replies;
    Check(
        !Detail::ProcessSmtp(
            unfiltered,
            pipelined,
            replies,
            [](const MailMessage& mail) {
                return mail.sender_.empty() && mail.recipients_ == std::vector<std::string>{"a"} &&
                       mail.data_.empty();
            },
            {}),
        "accept a null sender and no recipient filter");
    Check(pipelined.empty() && replies.ends_with("250 Message accepted\r\n"), "pipeline responses");
}

/**
 * @brief Verify quoted argument boundaries and backslash handling.
 */
void TestMailTokens() {
    std::string token;
    auto        input = "   atom \"quoted\\\" token\" tail"sv;
    Check(Detail::NextMailToken(input, token) && token == "atom", "atom token");
    Check(Detail::NextMailToken(input, token) && token == "quoted\" token", "quoted escape");
    Check(Detail::NextMailToken(input, token) && token == "tail" && input.empty(), "final atom");
    Check(!Detail::NextMailToken(input, token), "empty argument list");
    input = "    ";
    Check(!Detail::NextMailToken(input, token), "spaces only");
    input = "\"x\"y";
    Check(!Detail::NextMailToken(input, token), "missing token separator");
    input = "\"x\\";
    Check(!Detail::NextMailToken(input, token), "dangling escape");
    input = "\"\"";
    Check(Detail::NextMailToken(input, token) && token.empty(), "empty quoted argument");
}

/**
 * @brief Build a snapshot large enough to exercise mailbox response limits.
 */
std::shared_ptr<const std::vector<MailboxEntry>> LargeMailbox() {
    auto entries = std::make_shared<std::vector<MailboxEntry>>();
    entries->reserve(170000);
    for (std::uint32_t uid = 1; uid <= 170000; ++uid) {
        entries->push_back({uid + 100000U, {}});
    }
    return entries;
}

/**
 * @brief Drive POP3 authentication, read-only access and response limits.
 */
void TestPop3(const EventLoop::MailboxHandler& auth) {
    Detail::MailboxState state;
    std::string          input;
    std::string          output;
    const auto send = [&](std::string_view line, std::string_view reply, bool close = false) {
        input.append(line);
        output.clear();
        Check(Detail::ProcessPop3(state, input, output, auth) == close, line);
        Check(output.starts_with(reply) && (!reply.empty() || output.empty()), line);
    };
    send("PASS pw\r\n", "-ERR Authenticate first");
    send("USER\r\n", "-ERR Authenticate first");
    send("USER " + std::string(257, 'a') + "\r\n", "-ERR Authenticate first");
    send("USER u", "");
    Check(input == "USER u", "retain partial POP3 command");
    send("ser\r\n", "+OK Password required");
    send("PASS wrong\r\n", "-ERR Login failed");
    send("PASS pw\r\n", "+OK Mailbox ready");
    send("LIST 0\r\n", "-ERR Invalid message");
    send("RETR 99\r\n", "-ERR Invalid message");
    send("RETR\r\n", "-ERR Invalid message");
    send("RETR 1x\r\n", "-ERR Invalid message");
    send("TOP 1\r\n", "-ERR Invalid message");
    send("TOP 1 x\r\n", "-ERR Invalid message");
    send("UIDL 1\r\n", "+OK 1 10");
    send("LIST 2\r\n", "+OK 2 5");
    send("RETR 2\r\n", "+OK Message follows\r\nplain\r\n.\r\n");
    send("TOP 1 0\r\n", "+OK Message follows\r\nSubject: test\r\n\r\n.\r\n");
    send("DELE 1\r\n", "-ERR Read-only");
    state.messages_ = std::make_shared<const std::vector<MailboxEntry>>(std::vector<MailboxEntry>{
        {1, std::string(Detail::kMailboxReplyLimit, 'x')}
    });
    send("RETR 1\r\n", "-ERR Message too large");
    state.messages_ = LargeMailbox();
    send("UIDL\r\n", "-ERR Listing too large");
    Detail::MailboxState pipelined;
    std::string          command = "NOOP\r\n";
    std::string          replies(Detail::kMailboxReplyLimit + 1, 'x');
    Check(
        Detail::ProcessPop3(pipelined, command, replies, auth) &&
            replies.ends_with("-ERR Session limit exceeded\r\n"),
        "POP3 pipelined reply limit");
    send(std::string(511, 'x'), "-ERR Session limit", true);
}

/**
 * @brief Drive IMAP commands across login, selection and bounded FETCH replies.
 */
void TestImap(const EventLoop::MailboxHandler& auth) {
    Detail::MailboxState state;
    std::string          input;
    std::string          output;
    const auto send = [&](std::string_view line, std::string_view reply, bool close = false) {
        input.append(line);
        output.clear();
        Check(Detail::ProcessImap(state, input, output, auth) == close, line);
        Check(output.find(reply) != output.npos && (!reply.empty() || output.empty()), line);
    };
    send("\r\n", "* BAD Invalid command");
    send("* NOOP\r\n", "* BAD Invalid command");
    send("+ NOOP\r\n", "* BAD Invalid command");
    send(std::string(129, 'x') + " NOOP\r\n", "* BAD Invalid command");
    send("\"x y\" NOOP\r\n", "* BAD Invalid command");
    send("\x7f NOOP\r\n", "* BAD Invalid command");
    send("a\r\n", "* BAD Invalid command");
    send("a LIST\r\n", "a BAD Authenticate first");
    send("a LOGIN user wrong\r\n", "a NO Login failed");
    send("a LOGIN\r\n", "a BAD Authenticate first");
    send("a LOGIN user\r\n", "a BAD Authenticate first");
    send("a LOGIN user pw extra\r\n", "a BAD Authenticate first");
    send("b LOGIN \"us", "");
    Check(input == "b LOGIN \"us", "retain partial IMAP login");
    send("er\" \"pw\"\r\n", "b OK");
    send("c LSUB \"\" \"*\"\r\n", "* LSUB");
    send("d FETCH 1 FLAGS\r\n", "d BAD Select a mailbox first");
    send("e SELECT alternate\r\n", "e NO No such mailbox");
    send("e SELECT\r\n", "e NO No such mailbox");
    send("e SELECT INBOX\r\n", "READ-ONLY");
    send("f UID\r\n", "f BAD Missing UID");
    send("f FETCH\r\n", "f NO Unsupported");
    send("f FETCH 1\r\n", "f NO Unsupported");
    send("f FETCH 1 UNSUPPORTED\r\n", "f NO Unsupported");
    send("f FETCH 1 \x80\r\n", "f NO Unsupported");
    send("g FETCH 1:0,1, FLAGS\r\n", "* 1 FETCH");
    Check(output.find("* 2 FETCH") == output.npos, "empty sequence element and zero range bound");
    send("g FETCH 1 RFC822.SIZE\r\n", "RFC822.SIZE");
    send("g FETCH 0,bad,1x,:2,1:* (flags rfc822.size body.peek[header])\r\n", "* 2 FETCH");
    Check(
        output.find("FLAGS ()") != output.npos &&
            output.find("Subject: test\r\n\r\n") != output.npos &&
            output.find("plain") != output.npos && output.find(".body") == output.npos,
        "header-only FETCH");
    send("g UID FETCH 20:10 RFC822\r\n", "RFC822 {");
    send("g FETCH 1 (BODY[] BODY[HEADER])\r\n", "BODY[] {");
    send("h SEARCH SEEN\r\n", "h BAD Only SEARCH ALL");
    send("h SEARCH\r\n", "h BAD Only SEARCH ALL");
    send("h UID SEARCH ALL\r\n", "* SEARCH 10 20");
    send("i UNKNOWN\r\n", "i BAD Unsupported");
    send("i CHECK\r\n", "i OK");
    send("i CLOSE\r\n", "i OK");
    send("i EXAMINE INBOX\r\n", "i OK");
    send("i UNSELECT\r\n", "i OK");
    state.messages_ = std::make_shared<const std::vector<MailboxEntry>>();
    send("i SELECT INBOX\r\n", "* 0 EXISTS");
    send("i FETCH * UID\r\n", "i OK");
    state.messages_ = std::make_shared<const std::vector<MailboxEntry>>(std::vector<MailboxEntry>{
        {1, std::string(Detail::kMailboxReplyLimit, 'x')}
    });
    send("i FETCH 1 BODY[]\r\n", "i NO Unsupported or oversized");
    state.messages_ = std::make_shared<const std::vector<MailboxEntry>>(std::vector<MailboxEntry>{
        {1, std::string(Detail::kMailboxReplyLimit - 45, 'x')},
        {2, "x"}
    });
    send("i FETCH 1 BODY[]\r\n", "i OK");
    send("i FETCH 1:2 BODY[]\r\n", "i NO Unsupported or oversized");
    state.messages_ = LargeMailbox();
    send("i FETCH 1:* FLAGS\r\n", "i NO Unsupported or oversized");
    send("i UID SEARCH ALL\r\n", "i OK");
    send("i UID SEARCH ALL\r\ni NOOP\r\n", "* BYE Session limit", true);
    input.clear();
    send(std::string(4097, 'x'), "* BYE Session limit", true);
}

}  // namespace

void TestMail() {
    TestSmtp();
    TestMailTokens();
    const auto entries =
        std::make_shared<const std::vector<MailboxEntry>>(std::vector<MailboxEntry>{
            {10, "Subject: test\r\n\r\n.body\r\n"},
            {20,                          "plain"}
    });
    const EventLoop::MailboxHandler auth = [&](std::string_view user, std::string_view password) {
        return user == "user" && password == "pw" ? entries : nullptr;
    };
    TestPop3(auth);
    TestImap(auth);
}

}  // namespace XOS::Service::Tests
