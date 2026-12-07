#include "json.h"

namespace Net {

XOS::Common::Value JsonObject(std::initializer_list<std::pair<std::string, Detail::JsonInitializer>> fields) {
    XOS::Common::Value::Object object;
    for (const auto& [name, item] : fields) {
        if (!object.entries_.try_emplace(name, item.Value()).second) {
            throw std::invalid_argument("Duplicate JSON object field");
        }
    }
    return XOS::Common::Value(std::move(object));
}

XOS::Common::Value JsonArray(std::initializer_list<Detail::JsonInitializer> items) {
    XOS::Common::Value::Array array;
    array.reserve(items.size());
    for (const auto& item : items) {
        array.push_back(item.Value());
    }
    return XOS::Common::Value(std::move(array));
}

}  // namespace Net
