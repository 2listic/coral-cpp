#include "coral.h"

namespace coral
{
  Registration &
  Registration::mutex(const std::string &name)
  {
    auto &resource = NodeObject::initializers.at(key).execution_mutex;
    if (name.empty() || resource)
      reject("expected a single nonempty mutex name");

    // All plugins linked to the shared core resolve their names here.
    // The pool guard is never held while running a node.
    static std::mutex                                                   guard;
    static std::map<std::string, std::shared_ptr<std::recursive_mutex>> pool;
    const std::lock_guard<std::mutex> lock(guard);
    auto                             &entry = pool[name];
    if (!entry)
      entry = std::make_shared<std::recursive_mutex>();
    resource = entry;
    return *this;
  }
} // namespace coral
