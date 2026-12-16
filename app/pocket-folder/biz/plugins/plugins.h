/**
 * @file plugins.h
 * @brief Owns explicitly registered XCOM modules for this application.
 */

#ifndef APP_POCKET_FOLDER_BIZ_PLUGINS_PLUGINS_H
#define APP_POCKET_FOLDER_BIZ_PLUGINS_PLUGINS_H

#include <components/xcom/registry.h>
#include <vector>

namespace XOS::PocketFolder {

/**
 * @brief Accepts only caller-selected absolute module paths and unregisters in reverse order.
 */
class Plugins final {
public:

    /**
     * @brief Close registrations after all desktop windows have been released.
     */
    ~Plugins() {
        for (auto it = modules_.rbegin(); it != modules_.rend(); ++it) {
            (void)registry_.UnregisterModule(*it);
        }
        registry_.Shutdown();
    }

    /**
     * @brief Register a trusted module and validate its class declarations.
     * @param path Caller-specified native library.
     * @param diagnostic Receives loader details.
     * @return True on successful registration.
     */
    [[nodiscard]] bool Load(const std::filesystem::path& path, std::string& diagnostic) {
        Xcom::Id id{};
        if (!path.is_absolute() || registry_.LoadModule(path, id, &diagnostic) != XCOM_OK) {
            return false;
        }
        std::vector<Xcom::ClassInfo> entries;
        if (registry_.GetModuleClasses(id, entries) != XCOM_OK) {
            (void)registry_.UnregisterModule(id);
            return false;
        }
        modules_.push_back(id);
        return true;
    }

    /**
     * @brief Count active registrations.
     * @return Number of modules loaded from the command line.
     */
    [[nodiscard]] std::size_t Count() const noexcept {
        return modules_.size();
    }

private:

    /**
     * @brief Owns library lifetimes and class factories.
     */
    Xcom::Registry registry_;

    /**
     * @brief Registration order is also the reverse shutdown order.
     */
    std::vector<Xcom::Id> modules_;
};

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_PLUGINS_PLUGINS_H
