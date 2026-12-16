/**
 * @file service.h
 * @brief Route a single FSKit connection into its already leased mount tree.
 */

#ifndef STRATA_PLATFORM_MACOS_NATIVE_SERVICE_H
#define STRATA_PLATFORM_MACOS_NATIVE_SERVICE_H

#include "message.h"
#include "../../mount-tree.h"

#include <unordered_map>

namespace XOS::Strata::Platform::Native {

/**
 * @brief Reference held from lookup until reclaim, surviving rename and open unlink.
 */
struct Item {
    /**
     * @brief Current absolute path, empty after removal or replacement.
     */
    std::string path_;
    /**
     * @brief Descriptor retained across transfers, negative while closed.
     */
    int fd_ = -1;
    /**
     * @brief Parent item identity reported in stat replies.
     */
    std::uint64_t parent_ = 1;
};

/**
 * @brief One serialized connection. The host remains the only owner of file data.
 */
class Service final {
public:

    /**
     * @brief Borrow the namespace until driver teardown.
     * @param tree Live mount tree.
     */
    explicit Service(MountTree& tree) : tree_(tree) {
    }

    /**
     * @brief Release open descriptors on disconnect, including extension failure.
     */
    ~Service();

    /**
     * @brief Receive, execute and reply to a single frame.
     * @param socket Connected group socket.
     * @return Zero or a transport error. Operation errors are returned in the frame.
     */
    [[nodiscard]] int Step(int socket);

    /**
     * @brief Release all descriptors and flush any outstanding writes.
     * @return First positive POSIX error or zero.
     */
    [[nodiscard]] int Finish();

private:

    /**
     * @brief Execute one validated request in stream order.
     * @param request Header updated with reply fields.
     * @return Zero or a positive POSIX error.
     */
    int Dispatch(Message& request);

    /**
     * @brief Detect stale references to deleted and recreated paths.
     * @param id Registered node identity.
     * @param item Borrowed node record.
     * @param info Receives the latest attributes.
     * @param byName Require a live name even for open handles.
     * @return Zero or a positive POSIX error.
     */
    int Describe(std::uint64_t id, const Item& item, Version& info, bool byName = false);

    /**
     * @brief Enumerate complete directory records within one payload.
     * @param request Cookie and reply verifier.
     * @param directory Verified directory node.
     * @return Zero or a positive POSIX error.
     */
    int List(Message& request, const Item& directory);

    /**
     * @brief Acquire one stable file handle for this item.
     * @param id Expected identity.
     * @param item Borrowed node record.
     * @return Zero or a positive POSIX error.
     */
    int Open(std::uint64_t id, Item& item);

    /**
     * @brief Sole borrowed namespace and active references, indexed by FSKit id.
     */
    MountTree&                              tree_;
    std::unordered_map<std::uint64_t, Item> items_;

    /**
     * @brief Reuse request and reply capacity, each bounded by Message::limit_.
     */
    std::string input_, output_;

    /**
     * @brief Cache one namespace scan for successive directory cookies.
     */
    std::vector<std::string> names_;
    std::uint64_t            listing_ = 0, verifier_ = 0;
};

}

#endif
