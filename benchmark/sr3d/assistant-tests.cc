/**
 * @file assistant-tests.cc
 * @brief Check native assistant state and both wire protocols without contacting a provider.
 */

#include "app/sr3d/ai/session.h"
#include "app/sr3d/components/module/assistant/m.h"
#include "common/json/codec.h"
#include "common/thread/run-loop.h"

#include <iostream>
#include <stdexcept>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Keep checks active in optimized builds.
 * @param valid Condition required by the tested contract.
 * @param message Failure explanation for the test log.
 * @throws std::runtime_error When the assertion fails.
 */
void Check(bool valid, std::string_view message) {
    if (!valid) {
        throw std::runtime_error(std::string(message));
    }
}

/**
 * @brief Check endpoint normalization and the boundary for reusing a redacted credential.
 */
void CheckSettings() {
    /*
     * Only a matching normalized endpoint may reuse an empty password control.
     */
    Ai::Connection original{"https://example.test", "model", "dummy"};
    Check(
        original.Validate({}).empty() &&
            original.url_ == "https://example.test/v1/chat/completions",
        "base URL");
    Ai::Connection edit{"https://example.test/v1/", "next", ""};
    Check(edit.Validate(original).empty() && edit.token_ == original.token_, "same service");
    Ai::Connection change{"https://other.test/v1/", "next", ""};
    Check(change.Validate(original) == "@aiBadToken" && change.token_.empty(), "credential reuse");

    /*
     * The local test endpoint has no need for TLS. Public services must use it.
     */
    Ai::Connection loopback{"http://127.0.0.1:18887/v1/responses", "local", "dummy"};
    Check(loopback.Validate({}).empty(), "loopback");
    for (auto url :
         {"http://example.test",
          "http://localhost.example.test",
          "https://host:0",
          "https://user@host",
          "https://host/?key=private",
          "https://ho\nst"}) {
        Ai::Connection rejected{url, "model", "dummy"};
        Check(rejected.Validate({}) == "@aiBadUrl", "invalid URL");
    }
    Ai::Connection header{"https://example.test", "model", "dummy\r\nextra"};
    Check(header.Validate({}) == "@aiBadToken", "invalid credential");
}

/**
 * @brief Confirm that history, prepared attachments and tool events stay with one document.
 */
void CheckSessions() {
    /*
     * The second document deliberately reuses local identifiers on another event bus.
     */
    Common::RunLoop loop(32);
    auto            first     = std::make_shared<WindowEvents>(loop.GetTaskRunner());
    auto            second    = std::make_shared<WindowEvents>(loop.GetTaskRunner());
    const auto      translate = [](std::string_view key) { return std::string(key); };
    Ai::Session     session(first, translate);
    Ai::Session     other(second, translate);
    const auto      initial = session.Current().id_;
    session.SetScene(3, 1, 12345, true);
    session.Submit("@aiStats");
    Check(
        session.Current().turns_.back().items_.back().output_.find("12345") != std::string::npos,
        "local statistics");
    Check(other.Current().Empty(), "cross-document delivery");

    /*
     * File contents determine acceptance. A failed attachment must not trigger any request.
     */
    const auto assets = std::filesystem::path(SR3D_TEST_ASSETS);
    session.Attach(assets / "icons/ai-spark.svg");
    Check(!session.Current().image_ && !session.Current().image_error_.empty(), "non-image input");
    session.Attach(assets / "matcap/ivory.png");
    Check(session.Current().image_ && session.Current().image_->thumbnail_, "local image preview");
    session.Current().draft_ = "geometry";
    session.Start();
    Check(session.Current().Empty(), "new conversation");
    session.Resume(initial);
    Check(session.Current().draft_ == "geometry" && session.Current().image_, "restore draft");
    session.Submit("geometry");
    Check(session.Current().turns_.size() == 1 && session.Current().image_, "offline image draft");
    session.RemoveImage();

    /*
     * A late completion may not append to a finished local command.
     */
    first->Publish(Ai::Reply{initial, session.Current().turns_.back().id_, 0, "stale"});
    Check(session.Current().turns_.back().items_.size() == 3, "late completion");
    for (int i = 0; i < 75; ++i) {
        session.Submit("@aiStats");
    }
    Check(session.Current().turns_.size() == 64, "turn retention");
    for (int i = 0; i < 17; ++i) {
        session.Start();
        session.Submit("@aiStats");
    }
    Check(session.Threads().size() == 12, "conversation retention");
}

/**
 * @brief Verify mixed image input, credential separation and defensive response handling.
 */
void CheckProtocol() {
    /*
     * A previous connection must be unable to contribute messages to a new provider.
     */
    Ai::Thread thread;
    thread.turns_.push_back(
        {1,
         1,
         Ai::Status::COMPLETED,
         {{2, Ai::Kind::USER_MESSAGE, Ai::Status::COMPLETED, "old-data"}}});
    auto& turn       = thread.turns_.emplace_back();
    turn.generation_ = 2;
    auto& item       = turn.items_.emplace_back();
    item.text_       = "print";
    item.image_ =
        Ai::Attachment::Read(std::filesystem::path(SR3D_TEST_ASSETS) / "matcap/ivory.png");
    Check(item.image_.has_value(), "image fixture");
    for (bool responses : {false, true}) {
        Ai::Connection options{responses ? "/responses" : "/chat/completions", "model", "test-key"};
        auto           json = Common::WriteJson(Ai::Client::Encode(options, thread));
        Check(bool(json), "payload");
        const auto& wire = json.GetValue();
        Check(
            wire.find("old-data") == std::string::npos &&
                wire.find("test-key") == std::string::npos,
            "request boundaries");
        Check(
            wire.find("data:image/png;base64,") != std::string::npos &&
                wire.find(responses ? "input_image" : "image_url") != std::string::npos &&
                wire.find("print") != std::string::npos &&
                wire.find("ivory.png") == std::string::npos,
            "image encoding");
    }

    /*
     * Unknown names and multiple calls must not have partial side effects.
     */
    auto bad = Common::ParseJson(
        R"({"status":"completed","output":[{"type":"function_call","call_id":"x","name":"unregistered","arguments":"{}"}]})");
    Ai::Reply reply;
    Ai::Client::Decode(bad.GetValue(), true, reply);
    Check(reply.error_ == "@aiToolError", "unknown call");
    auto good = Common::ParseJson(
        R"({"choices":[{"message":{"content":[{"type":"text","text":"## Part"}]}}]})");
    reply = {};
    Ai::Client::Decode(good.GetValue(), false, reply);
    Check(reply.text_ == "## Part" && reply.error_.empty(), "structured text");
}

/**
 * @brief Keep the inspector unobstructed and the draggable header inside its tab.
 */
void CheckPlacement() {
    /*
     * Use a small workstation viewport and an intentionally off-screen saved position.
     */
    AssistantModel model;
    const auto     size   = SkSize::Make(960, 616);
    const auto     canvas = SkRect::MakeXYWH(4, 92, 608, 390);
    model.Change(AssistantAction::TOGGLE);
    Check(model.Open() && model.Reserved(size.width()) > 0, "initial dock");
    model.Change(AssistantAction::FLOAT);
    model.Move(SkPoint::Make(-700, 2500));
    Check(
        canvas.contains(model.Bounds(size, canvas)) && model.Reserved(size.width()) == 0,
        "floating bounds");
    model.Change(AssistantAction::COLLAPSE);
    Check(canvas.contains(model.Bounds(size, canvas)), "launcher bounds");
    model.Change(AssistantAction::RESTORE);
    Check(model.Placement() == AssistantModel::Mode::FLOATING, "restore prior placement");
    model.Change(AssistantAction::CLOSE);
    Check(!model.Open() && model.Reserved(size.width()) == 0, "close");
}

}
}

/**
 * @brief Run deterministic checks without launching the desktop or opening a network connection.
 * @return Zero for success or one for the first failed invariant.
 */
int main() {
    using namespace XOS::Sr3d::Detail;
    try {
        CheckSettings();
        CheckSessions();
        CheckProtocol();
        CheckPlacement();
        std::cout << "Sr3D assistant checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
