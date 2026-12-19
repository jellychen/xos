/**
 * @file lifetime-tests.cc
 * @brief Exercises mixed Python and C++ reference cycles without backend API access.
 */

#include <components/interpreter-py/interpreter.h>

#include <atomic>
#include <stdexcept>
#include <tuple>

namespace XOS::Python::Test {
namespace {

/**
 * @brief Native object retaining a Python callback which may itself own this object.
 */
struct Peer final {
    /**
     * @brief Count construction independently of the Python reference count.
     */
    Peer() {
        ++live_;
    }

    /**
     * @brief Count actual native destruction when all external and cyclic owners are gone.
     */
    ~Peer() {
        --live_;
    }

    /**
     * @brief Expose the exact strong references held on behalf of this instance.
     * @return Tuple of borrowed fields valid throughout a synchronous GC visit.
     */
    auto TraceReferences() noexcept {
        return std::tie(callback_);
    }

    /**
     * @brief Invoke the callback synchronously, allowing it to call back into this peer.
     * @param input Integer passed to the Python peer.
     * @return Callback result.
     * @throws std::exception For an absent or failing callback.
     */
    int Invoke(int input) const {
        return callback_.value().Call<int>(input);
    }

    /**
     * @brief Strong reference to the Python callable or no callback.
     */
    std::optional<Object> callback_;

    /**
     * @brief Number of currently live host instances.
     */
    static inline std::atomic<int> live_ = 0;
};

/**
 * @brief Reject an unexpected lifetime without depending on debug-only assertions.
 * @param condition Expected state of the reference graph.
 * @param message Failure diagnostic.
 * @throws std::runtime_error On premature destruction or a retained cycle.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

}

/**
 * @brief Collect reciprocal owners while preserving accessible objects and callback identity.
 * @throws std::exception If any reference graph retains or loses a peer incorrectly.
 */
void CheckCycles() {
    /*
     * The host owns the Python callback. A default argument of the callback retains its
     * native wrapper. While the host share is alive this is a reachable graph.
     */
    Interpreter py;
    auto        type = py.BindClass<Peer>("Peer");
    type.Property<&Peer::callback_>("callback").Method<&Peer::Invoke>("invoke");
    auto                      host        = std::make_shared<Peer>();
    const std::weak_ptr<Peer> weakHost    = host;
    const auto                weakWrapper = type.Wrap(host).Weak();
    Require(weakWrapper.Call().IsNone(), "identity table retained its wrapper");
    py.Bind("peer", type.Wrap(host));
    const auto weakPeer = py.Get("peer").Weak();
    Require(weakPeer.Call().Is(type.Wrap(host)), "traced identity was duplicated");
    py.Run(R"PY(
peer.callback = lambda n, owner=peer: n + (owner is not None)
assert peer.invoke(41) == 42
del peer
)PY");
    py.CollectGarbage();
    Require(host->Invoke(41) == 42 && !weakPeer.Call().IsNone(), "live host lost its peer");
    host.reset();
    py.CollectGarbage();
    Require(
        weakHost.expired() && weakPeer.Call().IsNone() && Peer::live_ == 0,
        "mixed strong cycle survived collection");

    /*
     * The collector must also handle owner graphs constructed entirely from Python,
     * including callbacks that reference several native objects at once.
     */
    py.Run(R"PY(
def connect():
    first = Peer()
    second = Peer()
    first.callback = lambda n: second.invoke(n)
    second.callback = lambda n: n + (first is not None)
    assert first.invoke(41) == 42
for i in range(1000):
    connect()
)PY");
    py.CollectGarbage();
    Require(Peer::live_ == 0, "native peer cycle leaked");

    /*
     * A method's receiver is a strong, GC-visible Python edge even when its namespace
     * is discarded. The captured C++ sentinel must be released with that same cycle.
     */
    std::weak_ptr<int> sentinel;
    const auto         weakReceiver = [&] {
        Interpreter local;
        local.Run("class Receiver: pass\nreceiver = Receiver()");
        const auto receiver = local.Get("receiver");
        auto       state    = std::make_shared<int>(40);
        sentinel            = state;
        local.Bind("forward", receiver, [state](const Object& self, int value) {
            return self.Get<int>("offset") + *state + value;
        });
        local.Run("receiver.offset = 1\nreceiver.call = forward\nassert receiver.call(1) == 42");
        return receiver.Weak();
    }();
    py.CollectGarbage();
    Require(weakReceiver.Call().IsNone() && sentinel.expired(), "callback receiver cycle leaked");
}

}
