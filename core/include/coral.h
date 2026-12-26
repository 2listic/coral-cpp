#ifndef CORAL_H
#define CORAL_H

#include <nlohmann/json.hpp> // JSON library

#include <algorithm>
#include <cctype>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "slog.h"

#if defined(__GNUC__)
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wmissing-braces"
#endif
#include <entt/entt.hpp>
#if defined(__GNUC__)
#  pragma GCC diagnostic pop
#endif
#include "magic_enum/magic_enum_all.hpp"
#include "type_name.h"
#include "utils.h"

/**
 * Refer to README.md for a comprehensive overview of the CORAL library.
 */

using json = nlohmann::json;

namespace coral
{
  using namespace magic_enum::bitwise_operators;

  // forward declarations
  class NodeObject;
  class Network;

  using NodeObjectPtr = std::shared_ptr<NodeObject>;

  /**
   * Exception thrown when an edge connects an output to an input of an
   * incompatible type.
   *
   * An output of type `T` can feed an input expecting type `E` if `T` is `E`,
   * or if `E` is an ancestor of `T` (see NodeObject::register_base).
   * Network::validate() checks the complete graph before any node runs and
   * throws once, listing every bad edge; NodeObject::bind_input() checks the
   * single input it binds.
   */
  class TypeMismatchException : public std::runtime_error
  {
  public:
    explicit TypeMismatchException(const std::string &message)
      : std::runtime_error(message)
    {}
  };

  namespace detail
  {
    template <typename... Args>
    inline std::tuple<
      std::shared_ptr<std::remove_const_t<std::remove_reference_t<Args>>>...>
    cast_args(const std::vector<NodeObjectPtr> &args);

    std::shared_ptr<entt::meta_any> &
    meta_any_ref(NodeObject &node);

    const std::shared_ptr<entt::meta_any> &
    meta_any_ref(const NodeObject &node);

    // Thread-safety: registration/aliasing is not thread-safe; do this
    // single-threaded before concurrent use.
    inline auto
    type_aliases() -> std::unordered_map<std::size_t, std::string> &
    {
      static std::unordered_map<std::size_t, std::string> aliases;
      return aliases;
    }

    inline auto
    type_aliases_mutex() -> std::mutex &
    {
      static std::mutex m;
      return m;
    }

    // Thread-safety: identifiers are stored in a shared static set without
    // synchronization.
    inline const char *
    store_identifier(const std::string &id)
    {
      static std::mutex                 mutex;
      static std::set<std::string>      identifiers;
      const std::lock_guard<std::mutex> lock(mutex);
      return identifiers.insert(id).first->c_str();
    }



    inline auto
    type_identifier(const entt::meta_type &type) -> std::string
    {
      if (!type)
        return {};

      const auto name = type.name();
      const std::string base(name.empty() ? type.info().name() : name);
      return base;
    }



  } // namespace detail

  namespace detail
  {
    /** \cond INTERNAL */
    /**
     * Provide a string that can be used as a hash for a type.
     */
    template <typename T>
    inline auto
    hash() -> std::string
    {
      using underlying_type = std::remove_cv_t<std::remove_reference_t<T>>;
      using stored_type     = std::shared_ptr<underlying_type>;

      std::string alias;
      {
        const std::lock_guard<std::mutex> lock(type_aliases_mutex());
        const auto                        it =
          type_aliases().find(typeid(underlying_type).hash_code());
        if (it != type_aliases().end())
          alias = it->second;
      }

      const auto  resolved_underlying = entt::resolve<underlying_type>();
      std::string base_identifier =
        !alias.empty() ?
          alias :
          (resolved_underlying ?
             type_identifier(resolved_underlying) :
             std::string(entt::type_id<underlying_type>().name()));

      const char *type_name_ptr = store_identifier(base_identifier);
      const auto type_id = entt::hashed_string{type_name_ptr}.value();
      entt::meta_factory<stored_type>().type(type_id, type_name_ptr);
      return base_identifier;
    }



    inline auto
    hash(const entt::meta_any &obj) -> std::string
    {
      return type_identifier(obj.type());
    }



    /**
     * Allow callers to override the canonical name used for a given type.
     */
    template <typename T>
    inline void
    set_type_alias(const std::string &alias)
    {
      using underlying_type = std::remove_cv_t<std::remove_reference_t<T>>;
      const std::lock_guard<std::mutex> lock(type_aliases_mutex());
      type_aliases()[typeid(underlying_type).hash_code()] = alias;
    }



    inline auto
    hash(const std::shared_ptr<entt::meta_any> &obj) -> std::string
    {
      return (obj && *obj) ? hash(*obj) : std::string{};
    }



    /**
     * Provide a string that can be used as a hash for a value instance.
     */
    template <typename T>
    inline auto
    hash(const T && /*unused*/) -> std::string
    {
      return hash<std::remove_cv_t<std::remove_reference_t<T>>>();
    }



    /** \endcond */
  } // namespace detail

  /**
   * Construct a pointer to a NodeObject from the arguments of the constructor.
   */
  template <typename... Args>
  inline auto
  make_node(Args &&...args) -> NodeObjectPtr
  {
    return std::make_shared<NodeObject>(args...);
  }



  /**
   * Construct a pointer to a NodeObject from a type T.
   */
  template <typename T>
  inline auto
  make_node() -> NodeObjectPtr
  {
    return std::make_shared<NodeObject>(detail::hash<T>());
  }



  /** Create a string literal, even when its text is a registered node ID. */
  inline NodeObjectPtr
  make_string(const std::string &value)
  {
    return make_node(std::make_shared<std::string>(value));
  }

  /**
   * The different types of connections that can be made between nodes.
   */
  enum class ConnectionType : unsigned int
  {

    /**
     * Invalid connection type
     */
    none = 0x000,

    /**
     * Input only
     */
    input = 0x001,

    /**
     * Output only
     */
    output = 0x002,

    /**
     * Input and output
     */
    pass_through = 0x003,

  };

  /**
   * The different types of nodes.
   */
  enum class NodeType : unsigned int
  {

    /**
     * The node has not been initialized with an object
     */
    none,

    /**
     * This is an abstract type. It will never be instantiated
     */
    abstract,

    /**
     * A type that may be stored in a NodeObject, but has no user-facing
     * constructor. Such types are normally produced by operation outputs.
     */
    output_only,

    /**
     * Trivially copyable and constructible types
     */
    elementary_constructor,

    /**
     * Non trivially copyable, but trivially constructible types
     */
    empty_constructor,

    /**
     * Non trivially copyable, and non trivially constructible types
     */
    constructor,

    /**
     * void member function
     */
    void_method,

    /**
     * void const member function
     */
    void_const_method,

    /**
     * non void member function
     */
    method,

    /**
     * non void const member function
     */
    const_method,

    /**
     * void function
     */
    void_function,

    /**
     * non void function
     */
    function,

    /**
     * Network node
     */
    network,
  };

  namespace detail
  {

    /** \cond INTERNAL */
    /**
     * Cast a type-erased shared pointer to one of its ancestors.
     */
    using Caster = std::function<std::shared_ptr<entt::meta_any>(
      std::shared_ptr<entt::meta_any>)>;

    /**
     * Store all std::functions needed to build a NodeObject.
     *
     * This type is internal and not part of the public API surface.
     */
    struct NodeObjectInitializer
    {
      /**
       * Human-readable type name (not serialized).
       */
      std::string type_name;

      /**
       * Node type enum.
       */
      NodeType node_type = NodeType::none;

      /**
       * Execution function for this node.
       */
      std::function<std::shared_ptr<
        entt::meta_any>(const NodeObjectPtr &, std::vector<NodeObjectPtr> args)>
        executor =
          [](const NodeObjectPtr &,
             std::vector<NodeObjectPtr>) -> std::shared_ptr<entt::meta_any> {
        return std::make_shared<entt::meta_any>();
      };

      /**
       * Parse a string into the stored value.
       */
      std::function<std::shared_ptr<entt::meta_any>(std::string)> parse_string;

      /**
       * Convert the stored value to a string.
       */
      std::function<std::string(std::shared_ptr<entt::meta_any>)> to_string;

      /**
       * Casts from this type to each of its ancestors (direct and indirect),
       * keyed by the ancestor's hash. Changed only by
       * NodeObject::register_base(), never reset by a re-registration.
       */
      std::map<std::string, Caster> ancestor_casters;

      /**
       * JSON serialization template for this node type.
       */
      mutable json json_serializer;
    };

    /**
     * Serialized node interface (arguments/inputs/outputs).
     */
    struct NodeInterface
    {
      /**
       * Argument descriptions.
       */
      json arguments = json::array();

      /**
       * Input indices.
       */
      json inputs = json::array();

      /**
       * Output indices.
       */
      json outputs = json::array();
    };

    /** \endcond */
  } // namespace detail

  /**
   * A port of a native operation, in the order used by its input or output
   * edges. The ID is unique within one direction. The display name may be
   * shared by several ports.
   */
  struct PortDescriptor
  {
    /** Persistent key within this direction. */
    std::string id;
    /** Human-readable label, which need not be unique. */
    std::string name;
    /** Registered type of the value. */
    std::string type;
    /** Index in the native argument table. */
    unsigned int argument = 0;
    /** Transitive base types of the produced value. */
    std::vector<std::string> bases;
    /** Input ordinal sharing this output's storage, if any. */
    std::optional<unsigned int> passthrough_input;
  };

  /** The resolved native interface. Configuration inputs such as a
   * literal's value are materialized by the service before execution.
   */
  struct NodeDescriptor
  {
    /** Native registry key. */
    std::string type;
    /** Required parameters in incoming edge order. */
    std::vector<PortDescriptor> inputs;
    /** Results and aliases in outgoing edge order. */
    std::vector<PortDescriptor> outputs;
  };

  /** Optional registry metadata for a function or method operation. */
  struct RegistryMetadata
  {
    RegistryMetadata() = default;

    RegistryMetadata(std::string operation,
                     std::string display_name = {},
                     std::string variant_name = {},
                     std::string description  = {},
                     std::string class_name   = {},
                     std::string method_name  = {})
      : operation(std::move(operation))
      , display_name(std::move(display_name))
      , variant_name(std::move(variant_name))
      , description(std::move(description))
      , class_name(std::move(class_name))
      , method_name(std::move(method_name))
    {}

    std::string operation;
    std::string display_name;
    std::string variant_name;
    std::string description;
    /** Canonical owning class for method-like function registrations. */
    std::string class_name;
    /** Canonical logical method name for method-like registrations. */
    std::string method_name;
    /** Port ID for a returned value. */
    std::string output_name = "result";
    /** Optional display labels keyed by the original argument or result ID.
     * Renaming a label leaves the persisted ID and invocation order unchanged.
     */
    std::map<std::string, std::string> port_labels;
  };


  /** Serialize optional operation metadata on a registry initializer. */
  inline void
  set_registry_metadata(detail::NodeObjectInitializer &initializer,
                        const RegistryMetadata        &metadata)
  {
    for (const auto &[id, label] : metadata.port_labels)
      {
        bool found = false;
        for (auto &arg : initializer.json_serializer.at("arguments"))
          if (arg.at("port_id") == id)
            {
              arg["name"]    = label;
              found          = true;
            }
        if (!found || id.empty() || label.empty())
          throw std::invalid_argument("Invalid label for port '" + id + "'.");
      }
    if (!metadata.operation.empty())
      initializer.json_serializer["operation"] = metadata.operation;
    if (!metadata.display_name.empty())
      initializer.json_serializer["display_name"] = metadata.display_name;
    if (!metadata.variant_name.empty())
      initializer.json_serializer["variant_name"] = metadata.variant_name;
    if (!metadata.description.empty())
      initializer.json_serializer["description"] = metadata.description;
    if (!metadata.class_name.empty())
      initializer.json_serializer["class_name"] = metadata.class_name;
    if (!metadata.method_name.empty())
      initializer.json_serializer["method_name"] = metadata.method_name;
  }

  /** Remove template arguments from a registered method's owner name. */
  inline std::string
  canonical_method_class_name(const std::string &class_name)
  {
    const auto template_start = class_name.find('<');
    return template_start == std::string::npos ?
             class_name :
             class_name.substr(0, template_start);
  }

  /** Add the canonical owner and member identity to a registered method. */
  inline void
  set_method_identity(detail::NodeObjectInitializer &initializer,
                      const std::string             &method_name)
  {
    const auto separator = method_name.rfind("::");
    if (separator == std::string::npos)
      return;

    if (!initializer.json_serializer.contains("operation"))
      initializer.json_serializer["operation"] = method_name;
    if (!initializer.json_serializer.contains("class_name"))
      initializer.json_serializer["class_name"] =
        canonical_method_class_name(method_name.substr(0, separator));
    if (!initializer.json_serializer.contains("method_name"))
      initializer.json_serializer["method_name"] =
        method_name.substr(separator + 2);
  }

  /**
   * Distinguish input arguments of a function from being input or input/output
   * arguments.
   */
  template <typename T>
  inline auto
  connection_type() -> ConnectionType
  {
    // For const reference types, we have input types
    if constexpr (std::is_reference_v<T> &&
                  std::is_const_v<std::remove_reference_t<T>>)
      return ConnectionType::input;
    // For non-const reference types, we have pass-through types
    else if constexpr (std::is_reference_v<T>)
      return ConnectionType::pass_through;
    else
      return ConnectionType::input;
  }

  /**
   * Store all std::functions that need to be used to build a NodeObject, and
   * the corresponding json serialization.
   */
  auto
  build_network_interface(const std::shared_ptr<Network> &net)
    -> detail::NodeInterface;

  /**
   * @class NodeObject
   * A class that represents an object of any type.
   *
   * The object itself is stored in a std::shared_ptr<entt::meta_any>. To allow
   * for serialization and to build non trivially constructible classes, the
   * actual type stored in std::shared_ptr<entt::meta_any> is a shared pointer
   * to the object.
   *
   * The object is built only when calling the operator() function. This allows
   * you to connect arguments to this object, in case the building of the object
   * requires other objects.
   *
   * @code
   * coral::NodeObject::register_elementary_type<int>();
   * coral::NodeObjectPtr value = coral::make_node(3);
   * if (value->ready())
   *   (void)(*value)();
   * int v = value->get<int>();
   * @endcode
   */
  class NodeObject : public std::enable_shared_from_this<NodeObject>
  {
  public:
    friend class Network;
    friend std::shared_ptr<entt::meta_any> &
    detail::meta_any_ref(NodeObject &);
    friend const std::shared_ptr<entt::meta_any> &
    detail::meta_any_ref(const NodeObject &);
    NodeObject() = default;

    /**
     * Construct a new object from trivially constructible and copyable types.
     */
    template <typename T>
    NodeObject(const T &data);

    /**
     * Construct NodeObject from a std::shared_ptr<entt::meta_any>. The
     * std::shared_ptr<entt::meta_any> is supposed to contain a shared pointer
     * to a registered type.
     */
    NodeObject(const std::shared_ptr<entt::meta_any> &data);

    /**
     * Construct a new object from a shared pointer to a type.
     */
    template <typename T>
    NodeObject(std::shared_ptr<T> data);

    /**
     * Look up an exact registered ID. Use make_string() for literal text.
     */
    NodeObject(const std::string &hash_str);

    /**
     * Build a NodeObject from a hash string.
     */
    NodeObject(const char *hash_str);

    /**
     * Return the registry of all types known to this class. If you try to
     * instantiate a class that is not in the registry, an exception will be
     * thrown.
     */
    static auto
    get_registry() -> json;

    /** Inspect this instance, including any nested network bindings.
     * The reference is valid until the interface is replaced.
     */
    const NodeDescriptor &
    descriptor() const
    {
      return ports;
    }

    /** Release registered plugin callbacks before unloading the backend. */
    static void
    clear_registry();


    static auto
    is_network_type(const std::string &hash_str) -> bool;

    static auto
    build_network_interface(const std::shared_ptr<entt::meta_any> &value)
      -> detail::NodeInterface;

    void
    override_interface(const json &arguments,
                       const json &inputs,
                       const json &outputs);

    auto
    ready() const -> bool;

    void
    parse_string(const std::string &value_str);

    auto
    to_string() const -> std::string;

    /**
     * Run the executor function of the object->
     *
     * @return true If the executor function was run successfully.
     * @return false If the executor function failed to run (i.e.,
     * if it failed when running or if some of the arguments were not ready.)
     */
    auto
    operator()() -> bool;

    /**
     * Bind all input ports in descriptor order. The producer owns its results.
     */
    void
    set_arguments(const std::vector<NodeObjectPtr> &args);

    /**
     * Register a new type in the json registry. This method does not add
     * constructors.
     */
    template <typename T>
    static auto
    register_json_header(const std::string &operation_id = "")
      -> detail::NodeObjectInitializer &;

    /**
     * Register a new type in the json registry, for types that require
     * additional arguments. This method does not add constructors.
     */
    template <typename T, typename... Args>
    static auto
    register_json_header(const std::vector<std::string> &arg_names,
                         const std::string              &operation_id = "")
      -> detail::NodeObjectInitializer &;

    /**
     * Register a type only as a value that can be produced by an operation.
     * No constructor node is added to the registry.
     */
    template <typename T>
    static auto
    register_output_type() -> detail::NodeObjectInitializer &;

    /**
     * Register a non-trivially constructible type T with constructor arguments.
     */
    template <typename T, typename... Args>
    static auto
    register_type(const std::vector<std::string> &arg_names)
      -> detail::NodeObjectInitializer &;

    /**
     * Register an elementary type. This is a type that does not require any
     * arguments to be constructed, it is trivially copyable, and its values
     * can be deduced from a string using
     * dealii::Patterns::Tools::parse_string().
     */
    template <typename T>
    static auto
    register_elementary_type() -> detail::NodeObjectInitializer &
    {
      auto &initializer                        = register_json_header<T>();
      initializer.json_serializer["node_type"] = "elementary_constructor";
      initializer.node_type = NodeType::elementary_constructor;

      // Special handling for std::string
      if constexpr (std::is_same_v<T, std::string>)
        {
          initializer.json_serializer["value"] = ""; // Empty string default
        }
      else
        {
          initializer.json_serializer["value"] = json(T()).dump();
        }

      add_constructor_result(initializer);

      // Add value parser
      initializer.parse_string =
        [](const std::string &value) -> std::shared_ptr<entt::meta_any> {
        auto t = std::make_shared<T>();

        if constexpr (std::is_same_v<T, std::string>)
          {
            *t = value;
          }
        else
          {
            // For non-string types, use standard JSON parsing
            *t = json::parse(value).get<T>();
          }

        return std::make_shared<entt::meta_any>(t);
      };

      // Add to the initializer the emtpy executor.
      initializer.executor = [](const NodeObjectPtr &,
                                const std::vector<NodeObjectPtr> &args)
        -> std::shared_ptr<entt::meta_any> {
        if (args.size() != 0)
          throw std::runtime_error("Wrong number of arguments.");
        return std::make_shared<entt::meta_any>(std::make_shared<T>());
      };

      // Add value parser
      initializer.to_string =
        [](const std::shared_ptr<entt::meta_any> &value) -> std::string {
        const auto ptr = value->template try_cast<std::shared_ptr<T>>();
        if (ptr == nullptr)
          throw std::runtime_error(
            "Could not cast meta_any to requested shared_ptr type.");
        const T &t = **ptr;

        if constexpr (std::is_same_v<T, std::string>)
          {
            return t;
          }
        else
          {
            // For non-string types, use standard JSON serialization
            return json(t).dump();
          }
      };
      return initializer;
    }

    /**
     * Register a trivially constructible type. This is a type that does not
     * require any arguments to be constructed, but it is not trivially
     * copyable. This is the case for example of dealii::Triangulation<2>.
     */
    template <typename T>
    static auto
    register_type() -> detail::NodeObjectInitializer &
    {
      auto &initializer                        = register_json_header<T>();
      initializer.json_serializer["node_type"] = "empty_constructor";
      initializer.node_type                    = NodeType::empty_constructor;
      add_constructor_result(initializer);

      // Add to the initializer the emtpy executor.
      initializer.executor = [](const NodeObjectPtr &,
                                const std::vector<NodeObjectPtr> &args)
        -> std::shared_ptr<entt::meta_any> {
        if (args.size() != 0)
          throw std::runtime_error("Wrong number of arguments.");
        return std::make_shared<entt::meta_any>(std::make_shared<T>());
      };
      return initializer;
    }

    /**
     * Register an abstract type. This is a type that will never be
     * constructed.
     */
    template <typename T>
    static auto
    register_abstract_type() -> detail::NodeObjectInitializer &
    {
      auto &initializer                        = register_json_header<T>();
      initializer.json_serializer["node_type"] = "abstract";
      initializer.node_type                    = NodeType::abstract;

      // Add to the initializer the emtpy executor.
      initializer.executor =
        [](const NodeObjectPtr &,
           std::vector<NodeObjectPtr>) -> std::shared_ptr<entt::meta_any> {
        return std::make_shared<entt::meta_any>(std::shared_ptr<T>());
      };
      return initializer;
    }

    /**
     * Declare that T derives from B ("T is-a B"): a T node can then be used
     * wherever a B is expected (by reference, const reference or value).
     *
     * All ancestors are tracked: after register_base<A, B>() and
     * register_base<B, C>(), in any order, A is also a C. A type not yet
     * registered is registered as abstract; a later register_type() keeps
     * the inheritance information.
     *
     * @code
     * NodeObject::register_type<A, unsigned int>("degree");
     * NodeObject::register_base<A, B1>();
     * NodeObject::register_base<A, B2>();
     * @endcode
     *
     * @note An ancestor reachable through several paths (diamond) is cast
     * through the first path registered: correct for virtual inheritance,
     * picks one sub-object for non-virtual diamonds.
     */
    template <typename T, typename B>
    static void
    register_base();

    /**
     * Same as register_type(const std::vector<std::string> &), for objects
     * that require a single argument.
     */
    template <typename T, typename Arg>
    static auto
    register_type(const std::string &arg_name)
      -> detail::NodeObjectInitializer &
    {
      return register_type<T, Arg>(std::vector<std::string>{{arg_name}});
    }

    template <typename T, typename ReturnType, typename... Args>
    using MethodPtr = ReturnType (T::*)(Args...);

    template <typename T, typename ReturnType, typename... Args>
    using ConstMethodPtr = ReturnType (T::*)(Args...) const;

    /**
     * Register a mutating member function. Supply the operation and receiver
     * IDs followed by the parameter IDs. A non-void method names its return
     * port with RegistryMetadata::output_name. The receiver is passed through.
     */
    template <typename T, typename ReturnType, typename... Args>
    static void
    register_method(MethodPtr<T, ReturnType, Args...> ptr,
                    std::vector<std::string>          arg_names,
                    RegistryMetadata                  metadata = {})
    {
      register_member<T &, ReturnType, Args...>(ptr,
                                                std::move(arg_names),
                                                metadata);
    }

    /**
     * Like register_method(), with a std::shared_ptr<T> receiver. The
     * handle must own an object when the method runs.
     */
    template <typename T, typename ReturnType, typename... Args>
    static void
    register_shared_method(MethodPtr<T, ReturnType, Args...> ptr,
                           std::vector<std::string>          arg_names,
                           RegistryMetadata                  metadata = {})
    {
      register_member<std::shared_ptr<T> &, ReturnType, Args...>(
        ptr, std::move(arg_names), metadata);
    }

    /** Register a const method. Its receiver is an input only. */
    template <typename T, typename ReturnType, typename... Args>
    static void
    register_method(ConstMethodPtr<T, ReturnType, Args...> ptr,
                    std::vector<std::string>               arg_names,
                    RegistryMetadata                       metadata = {})
    {
      register_member<const T &, ReturnType, Args...>(ptr,
                                                      std::move(arg_names),
                                                      metadata);
    }

    /**
     * Register one operation. The first name is the unique ID, followed by
     * the input port IDs in C++ parameter order. Metadata may group overloads
     * under a common operation and label the result independently.
     */
    template <typename ReturnType, typename... Args>
    static void
    register_function(std::function<ReturnType(Args...)> ptr,
                      std::vector<std::string>           arg_names,
                      RegistryMetadata                   metadata = {});

    // Overload for raw function pointers
    template <typename ReturnType, typename... Args>
    static void
    register_function(ReturnType (*ptr)(Args...),
                      std::vector<std::string> arg_names,
                      RegistryMetadata         metadata = {});

    // Helper to deduce template arguments automatically
    template <typename Lambda>
    static void
    register_function(Lambda                   func,
                      std::vector<std::string> arg_names,
                      RegistryMetadata         metadata = {});

    /**
     * Get a shared pointer of the stored object->
     *
     * Will throw if the object is not ready, or if the stored object is not
     * of the requested type.
     */
    template <typename T>
    auto
    get_shared() -> std::shared_ptr<T>;

    /**
     * Get a writeable reference to the stored object->
     */
    template <typename T>
    T &
    get();

    /**
     * Get a const reference to the stored object->
     */
    template <typename T>
    const T &
    get() const;

    /**
     * Return a Pointer to the ith output.
     */
    NodeObjectPtr
    get_output(const unsigned int index);

    /**
     * Returns true if the input at @p index is bound to a node.
     */
    bool
    is_input_bound(const unsigned int index) const;

    /**
     * Returns true if the input at @p index is a pass-through input.
     */
    bool
    is_passthrough_input(const unsigned int index) const;

    /**
     * Returns true if any inputs are unbound.
     */
    bool
    has_unbound_inputs() const;

    /**
     * Return a Pointer to the @p index -th input.
     */
    NodeObjectPtr
    get_input(const unsigned int index);

    /**
     * Bind an input slot to a NodeObject.
     *
     * @p value must be of the input's type, or of a type derived from it
     * (see register_base); otherwise TypeMismatchException is thrown and the
     * input is left unchanged.
     *
     * @code
     * node->bind_input(0, other);
     * @endcode
     */
    void
    bind_input(const unsigned int index, const NodeObjectPtr &value);

    /**
     * Get a shared pointer to the underlying object (const).
     */
    template <typename T>
    std::shared_ptr<const T>
    get_shared() const;

    /**
     * Assign from a shared pointer to a registered type.
     */
    template <typename T>
    NodeObject &
    operator=(std::shared_ptr<T> data);

    /**
     * Assign from a value of a registered type.
     */
    template <typename T>
    NodeObject &
    operator=(const T &data);

    /**
     * Return the JSON info record for this node.
     */
    const json &
    get_info() const;

    /**
     * Get the hash of the stored object->
     */
    std::string
    hash() const;

    /**
     * Return true if this object can be passed where an object of type
     * `type` (a hash string) is expected: `type` is this object's own type,
     * or one of its ancestors (see register_base).
     *
     * Uses the same ancestor table as get_shared(), so a type accepted here
     * is also accepted by get_shared() at run time.
     */
    bool
    is_compatible_with(const std::string &type) const;

    /**
     * Return the human-readable type name for this node.
     */
    std::string
    type_name() const;

    /**
     * Return the node type enum.
     */
    NodeType
    node_type() const;

    /**
     * Get the number of arguments that this node has.
     */
    size_t
    n_arguments() const;

    /**
     * Get the number of inputs.
     */
    size_t
    n_inputs() const;

    /**
     * Get the number of outputs.
     */
    size_t
    n_outputs() const;

    /**
     * Get the qualified_id of this node.
     * Returns empty string if qualified_id is not set.
     */
    std::string
    get_qualified_id() const;

    /**
     * Set the qualified_id of this node.
     */
    void
    set_qualified_id(const std::string &id);

  private:
    /**
     * Return true if an output index maps to a pass-through argument.
     */
    bool
    is_passthrough_output(const unsigned int index) const;

    /**
     * Return a diagnostic naming the port, node and both types when
     * @p value cannot feed input @p index. Return std::nullopt otherwise.
     */
    std::optional<std::string>
    input_type_mismatch(const unsigned int index,
                        const NodeObject  &value) const;

    /**
     * The actual object is stored here as a std::shared_ptr<entt::meta_any>.
     */
    std::shared_ptr<entt::meta_any> object;

    /**
     * Anything required to build a std::shared_ptr<T> object, and to
     * manipulate it.
     */
    detail::NodeObjectInitializer initializer;

    /**
     * The arguments to pass to the executor.
     */
    std::vector<NodeObjectPtr> arguments;

    /**
     * Arguments to connection type.
     */
    std::vector<ConnectionType> arguments_types;

    /**
     * Track the bound inputs.
     */
    std::vector<bool> input_bound;

    /**
     * A list of all known types and their initializers.
     */
    // Thread-safety: registration is not synchronized; treat as
    // single-threaded init before concurrent use.
    static inline std::map<std::string, detail::NodeObjectInitializer>
      initializers;

    /**
     * Hash string that identifies the Network node type.
     */
    static inline std::string network_type_hash;

    /**
     * Builder for network interfaces from stored values.
     */
    static inline std::function<detail::NodeInterface(
      const std::shared_ptr<entt::meta_any> &)>
      network_interface_builder;

    friend class FunctionRegistration;

    /** Install a typed signature. A declaration assigns IDs in input order. */
    template <typename T, typename... Args>
    static auto
    register_signature(const std::string              &operation_id,
                       const std::vector<std::string> &arg_names = {})
      -> detail::NodeObjectInitializer &;

    // std::invoke accepts both object and shared-pointer receivers. Keep
    // the receiver at argument zero and the method result at argument one.
    template <typename Receiver,
              typename Result,
              typename... Args,
              typename Method>
    static void
    register_member(Method                   ptr,
                    std::vector<std::string> names,
                    const RegistryMetadata  &metadata)
    {
      if (names.size() != sizeof...(Args) + 2 || names.front().empty())
        throw std::runtime_error(
          "Expected method ID, receiver ID and one ID per input.");
      const auto name = names.front();
      names.erase(names.begin());
      constexpr bool read_only =
        std::is_const_v<std::remove_reference_t<Receiver>>;
      if constexpr (std::is_void_v<Result>)
        {
          auto &init =
            register_json_header<Method, Receiver, Args...>(names, name);
          set_executor<Result, Receiver, Args...>(
            init,
            ptr,
            read_only ? NodeType::void_const_method : NodeType::void_method,
            name,
            metadata);
        }
      else
        {
          names.insert(names.begin() + 1, metadata.output_name);
          register_output_type<Result>();
          auto &init =
            register_json_header<Method, Receiver, Result &, Args...>(names,
                                                                      name);
          set_output_only(init, 1);
          set_executor<Result, Receiver, Args...>(init,
                                                  ptr,
                                                  read_only ?
                                                    NodeType::const_method :
                                                    NodeType::method,
                                                  name,
                                                  metadata);
        }
    }

    template <typename T>
    static void
    check_receiver(const T &)
    {}

    template <typename T>
    static void
    check_receiver(const std::shared_ptr<T> &handle)
    {
      if (!handle)
        throw std::runtime_error("Cannot invoke a method on a null handle.");
    }

    /** Invoke a function or method using only its actual C++ arguments.
     * Direct construction from the returned prvalue supports immobile types.
     * The slot is shared with any consumer already bound to this output.
     */
    template <typename Result, typename... Args, typename Callable>
    static void
    set_executor(detail::NodeObjectInitializer &init,
                 Callable                       ptr,
                 NodeType                       kind,
                 const std::string             &name,
                 const RegistryMetadata        &metadata)
    {
      static_assert(!std::is_reference_v<Result>,
                    "Wrap reference returns in an explicitly owned handle.");
      init.node_type                    = kind;
      init.json_serializer["node_type"] = magic_enum::enum_name(kind);
      set_registry_metadata(init, metadata);
      set_method_identity(init, name);
      std::string result_type;
      if constexpr (!std::is_void_v<Result>)
        result_type = detail::hash<Result>();
      init.executor = [ptr, result_type](const NodeObjectPtr       &node,
                                         std::vector<NodeObjectPtr> args) {
        constexpr bool member = std::is_member_function_pointer_v<Callable>;
        constexpr unsigned int slot = member ? 1 : 0;
        NodeObjectPtr          result;
        if constexpr (!std::is_void_v<Result>)
          {
            result = args.at(slot);
            if (!result || result == node || result->hash() != result_type)
              throw std::runtime_error("Invalid result slot.");
            args.erase(args.begin() + slot);
          }
        auto values = detail::cast_args<Args...>(args);
        if constexpr (member)
          check_receiver(*std::get<0>(values));
        std::apply(
          [&](auto &...values) {
            if constexpr (std::is_void_v<Result>)
              std::invoke(ptr, *values...);
            else
              {
                using Value = std::remove_cv_t<Result>;
                auto value  = std::shared_ptr<Value>(
                  new Value(std::invoke(ptr, *values...)));
                result->object =
                  std::make_shared<entt::meta_any>(std::move(value));
              }
          },
          values);
        return std::make_shared<entt::meta_any>(
          std::make_shared<Callable>(ptr));
      };
    }

    /** Constructor results have a real port. Their storage is the object. */
    static void
    add_constructor_result(detail::NodeObjectInitializer &initializer)
    {
      auto &record = initializer.json_serializer;
      auto &args   = record.at("arguments");
      record.at("outputs").push_back(args.size());
      args.push_back({{"name", "result"},
                      {"port_id", "result"},
                      {"type", record.at("type")},
                      {"connection_type", "output"}});
    }

    bool
    constructs_object() const
    {
      const auto kind = initializer.node_type;
      return kind == NodeType::constructor ||
             kind == NodeType::empty_constructor ||
             kind == NodeType::elementary_constructor;
    }

    /**
     * Mark an argument as output-only in the JSON metadata.
     */
    static void
    set_output_only(detail::NodeObjectInitializer &initializer,
                    unsigned int                   arg_index);

    /** Resolve slot indices once and use them throughout execution. */
    NodeDescriptor ports;

    static NodeDescriptor
    describe(const json &definition);

    /**
     * Initialize argument list and connection types from JSON metadata.
     */
    void
    initialize_arguments();

    /**
     * Configure network-specific interface overrides.
     */
    void
    setup_network_if_needed();

  public:
    /**
     * Bind all inputs using a list of node/output pairs.
     *
     * Each pair is bound with bind_input(), so the same type check applies:
     * throws TypeMismatchException on the first incompatible input (earlier
     * inputs stay bound).
     *
     * @code
     * node->bind_inputs({{upstream, 0}});
     * @endcode
     */
    void
    bind_inputs(
      const std::vector<std::pair<NodeObjectPtr, unsigned int>> &inputs);
  };

  // Template implementations kept in the main header for visibility.
  template <typename T>
  inline NodeObject::NodeObject(const T &data)
    : NodeObject(std::make_shared<T>(data))
  {}

  template <typename T>
  inline NodeObject::NodeObject(std::shared_ptr<T> data)
  {
    object        = std::make_shared<entt::meta_any>(data);
    auto hash_str = detail::hash<T>();
    try
      {
        initializer = initializers.at(hash_str);
      }
    catch (const std::out_of_range &)
      {
        throw std::runtime_error(
          "Type " + std::string(typeid(T).name()) +
          " is not registered. Before using it, you should call "
          "one of the NodeObject::register_*<" +
          std::string(typeid(T).name()) + ">(...) functions.");
      }
    initialize_arguments();
    setup_network_if_needed();
  }



  template <typename T>
  inline auto
  NodeObject::register_json_header(const std::string &operation_id)
    -> detail::NodeObjectInitializer &
  {
    const auto hash_str =
      operation_id.empty() ? detail::hash<T>() : operation_id;
    auto it       = initializers.find(hash_str);
    if (it != initializers.end())
      {
        if (!operation_id.empty() ||
            it->second.node_type == NodeType::function ||
            it->second.node_type == NodeType::void_function ||
            it->second.node_type == NodeType::method ||
            it->second.node_type == NodeType::const_method ||
            it->second.node_type == NodeType::void_method ||
            it->second.node_type == NodeType::void_const_method)
          throw std::invalid_argument("Duplicate operation ID: " + hash_str);
        // Reset the construction part, keep the inheritance part
        detail::NodeObjectInitializer fresh;
        fresh.ancestor_casters = std::move(it->second.ancestor_casters);
        for (const char *key : {"bases", "derived"})
          if (it->second.json_serializer.contains(key))
            fresh.json_serializer[key] =
              std::move(it->second.json_serializer[key]);
        it->second = std::move(fresh);
      }

    auto &initializer                        = initializers[hash_str];
    initializer.type_name                    = boost::core::type_name<T>();
    initializer.json_serializer["type"]      = hash_str;
    initializer.json_serializer["arguments"] = json::array();
    initializer.json_serializer["inputs"]    = json::array();
    initializer.json_serializer["outputs"]   = json::array();
    return initializer;
  }



  template <typename T, typename... Args>
  inline auto
  NodeObject::register_json_header(const std::vector<std::string> &arg_names,
                                   const std::string              &operation_id)
    -> detail::NodeObjectInitializer &
  {
    if (arg_names.size() != sizeof...(Args) ||
        std::find(arg_names.begin(), arg_names.end(), "") != arg_names.end())
      throw std::invalid_argument("Each argument requires a nonempty ID.");
    return register_signature<T, Args...>(operation_id, arg_names);
  }



  template <typename T, typename... Args>
  inline auto
  NodeObject::register_signature(const std::string              &operation_id,
                                 const std::vector<std::string> &arg_names)
    -> detail::NodeObjectInitializer &
  {
    // Resolve every parameter type before reserving an operation ID.
    std::vector<NodeObjectPtr> args = {std::make_shared<NodeObject>(
      std::shared_ptr<std::remove_cv_t<std::remove_reference_t<Args>>>())...};

    std::vector<ConnectionType> arg_connection_types = {
      connection_type<Args>()...};


    auto &initializer = register_json_header<T>(operation_id);
    for (unsigned int i = 0; i < args.size(); ++i)
      {
        auto &arg              = initializer.json_serializer["arguments"][i];
        arg["port_id"]         = arg_names.empty() ? "" : arg_names.at(i);
        arg["name"]            = arg.at("port_id");
        arg["type"]            = args[i]->hash();
        arg["connection_type"] = magic_enum::enum_name(arg_connection_types[i]);
        if ((arg_connection_types[i] & ConnectionType::input) !=
            ConnectionType::none)
          initializer.json_serializer["inputs"].push_back(i);
        if ((arg_connection_types[i] & ConnectionType::output) !=
            ConnectionType::none)
          initializer.json_serializer["outputs"].push_back(i);
      }
    return initializer;
  }



  template <typename T>
  inline auto
  NodeObject::register_output_type() -> detail::NodeObjectInitializer &
  {
    using PlainType     = std::remove_cv_t<std::remove_reference_t<T>>;
    const auto hash_str = detail::hash<PlainType>();
    const auto existing = initializers.find(hash_str);
    if (existing != initializers.end())
      {
        if (existing->second.node_type == NodeType::none)
          {
            existing->second.json_serializer["node_type"] = "output_only";
            existing->second.node_type = NodeType::output_only;
          }
        return existing->second;
      }

    auto &initializer = register_json_header<PlainType>();
    initializer.json_serializer["node_type"] = "output_only";
    initializer.node_type                    = NodeType::output_only;
    return initializer;
  }



  /**
   * json serialization of a Nodeobject->
   */
  void
  to_json(json &j, const NodeObjectPtr &obj);

  /**
   * json deserialization of a Nodeobject->
   */
  void
  from_json(const json &j, NodeObjectPtr &obj);

  namespace detail
  {

    /** \cond INTERNAL */
    /**
     * Implementation of cast_args.
     */
    template <typename... Args, std::size_t... Is>
    inline std::tuple<
      std::shared_ptr<std::remove_const_t<std::remove_reference_t<Args>>>...>
    cast_args_impl(const std::vector<NodeObjectPtr> &args,
                   std::index_sequence<Is...>)
    {
      try
        {
          return std::make_tuple(
            args[Is]
              ->get_shared<
                std::remove_const_t<std::remove_reference_t<Args>>>()...);
        }
      catch (const std::exception &e)
        {
          throw std::runtime_error(e.what());
        }
    }



    /**
     * Cast a vector of NodeObject arguments to a tuple of shared pointers.
     */
    template <typename... Args>
    inline std::tuple<
      std::shared_ptr<std::remove_const_t<std::remove_reference_t<Args>>>...>
    cast_args(const std::vector<NodeObjectPtr> &args)
    {
      return cast_args_impl<Args...>(args, std::index_sequence_for<Args...>{});
    }

    /** \endcond */
  } // namespace detail

  /**
   * Connect the inputs of a node.
   *
   * This function sets the inputs of @p node to the output connectors of
   * nodes in @p inputs, in particular, it sets the input of the node to
   * @p inputs[i].first->outputs[inputs[i].second].
   *
   * @param node The node to connect
   * @param inputs The pair input/output connector of the node
   *
   * @code
   * coral::connect(node, {{upstream, 0}});
   * @endcode
   */
  void
  connect(
    NodeObjectPtr                                             &node,
    const std::vector<std::pair<NodeObjectPtr, unsigned int>> &inputs = {});

  template <typename T, typename... Args>
  inline auto
  NodeObject::register_type(const std::vector<std::string> &arg_names)
    -> detail::NodeObjectInitializer &
  {
    auto &initializer = register_json_header<T, Args...>(arg_names);
    initializer.json_serializer["node_type"] = "constructor";
    initializer.node_type                    = NodeType::constructor;
    add_constructor_result(initializer);

    // And the executor.
    initializer.executor = [&initializer](const NodeObjectPtr &,
                                          std::vector<NodeObjectPtr> args)
      -> std::shared_ptr<entt::meta_any> {
      if (args.size() != sizeof...(Args))
        throw std::runtime_error("Wrong number of arguments.");
      auto tuple = detail::cast_args<Args...>(args);
      slog_debug("constructor: %s", initializer.type_name.c_str());
      return std::apply(
        [](auto &&...unpackedArgs) {
          return std::make_shared<entt::meta_any>(
            std::make_shared<T>(*unpackedArgs...));
        },
        tuple);
    };
    return initializer;
  }



  template <typename T, typename B>
  inline void
  NodeObject::register_base()
  {
    static_assert(std::is_base_of_v<B, T> && !std::is_same_v<B, T>,
                  "register_base<T, B>(): T must derive from B.");

    const auto t_hash = detail::hash<T>();
    const auto b_hash = detail::hash<B>();
    if (initializers.find(t_hash) == initializers.end())
      register_abstract_type<T>();
    if (initializers.find(b_hash) == initializers.end())
      register_abstract_type<B>();

    auto &t_init = initializers.at(t_hash);
    auto &b_init = initializers.at(b_hash);

    // Direct caster T -> B.
    const detail::Caster c_TB =
      [](std::shared_ptr<entt::meta_any> a) -> std::shared_ptr<entt::meta_any> {
      const auto ptr = a->template try_cast<std::shared_ptr<T>>();
      if (ptr == nullptr)
        throw std::runtime_error("Could not cast derived type to base.");
      return std::make_shared<entt::meta_any>(
        std::static_pointer_cast<B>(*ptr));
    };

    // Casters from T to B and to each ancestor of B.
    std::map<std::string, detail::Caster> new_ancestors = {{b_hash, c_TB}};
    for (const auto &[c_hash, c_BC] : b_init.ancestor_casters)
      new_ancestors[c_hash] = [c_TB, c_BC](std::shared_ptr<entt::meta_any> a) {
        return c_BC(c_TB(a));
      };

    // T and each descendant of T, with its caster to T.
    std::vector<std::pair<std::string, detail::Caster>> targets = {
      {t_hash, [](std::shared_ptr<entt::meta_any> a) { return a; }}};
    if (t_init.json_serializer.contains("derived"))
      for (const auto &d : t_init.json_serializer["derived"])
        {
          const auto d_hash = d.template get<std::string>();
          targets.emplace_back(
            d_hash, initializers.at(d_hash).ancestor_casters.at(t_hash));
        }

    for (const auto &[d_hash, c_DT] : targets)
      {
        auto &d_init = initializers.at(d_hash);
        for (const auto &[x_hash, c_TX] : new_ancestors)
          {
            // Already an ancestor: repeated call, or diamond (first path wins)
            if (d_init.ancestor_casters.count(x_hash) > 0)
              continue;
            d_init.ancestor_casters[x_hash] =
              [c_TX, c_DT](std::shared_ptr<entt::meta_any> a) {
                return c_TX(c_DT(a));
              };
            d_init.json_serializer["bases"].push_back(x_hash);
            initializers.at(x_hash).json_serializer["derived"].push_back(
              d_hash);
          }
      }
  }



  /**
   * Declare a single C++ callable during plugin initialization.
   *
   * The registry owns the executor and the typed argument table immediately.
   * Each input() names the next parameter. Discovery and node construction
   * reject any remaining unnamed port. Finish the chain before using the
   * registry. No registration work or validation runs in a destructor.
   */
  class FunctionRegistration
  {
  public:
    template <typename ReturnType, typename... Args>
    FunctionRegistration(const std::string                 &id,
                         std::function<ReturnType(Args...)> ptr)
      : key(id)
    {
      if (id.empty() || !ptr)
        throw std::invalid_argument("Expected a function ID and callable.");
      if constexpr (std::is_void_v<ReturnType>)
        {
          auto &init =
            NodeObject::register_signature<decltype(ptr), Args...>(id);
          NodeObject::set_executor<ReturnType, Args...>(
            init, ptr, NodeType::void_function, id, {});
        }
      else
        {
          NodeObject::register_output_type<ReturnType>();
          auto &init = NodeObject::
            register_signature<decltype(ptr), ReturnType &, Args...>(id);
          NodeObject::set_output_only(init, 0);
          auto &result = init.json_serializer.at("arguments").at(0);
          name_port(result, "result", {});
          NodeObject::set_executor<ReturnType, Args...>(
            init, ptr, NodeType::function, id, {});
        }
    }

    FunctionRegistration(const FunctionRegistration &) = delete;
    FunctionRegistration &
    operator=(const FunctionRegistration &) = delete;

    /** The human-readable title. The registry key remains unchanged. */
    FunctionRegistration &
    display_name(const std::string &name)
    {
      definition()["display_name"] = name;
      return *this;
    }

    /** Explain the operation to users and discovery clients. */
    FunctionRegistration &
    description(const std::string &text)
    {
      definition()["description"] = text;
      return *this;
    }

    /** Select the palette section advertised by discovery. */
    FunctionRegistration &
    category(const std::string &name)
    {
      if (name.empty())
        reject("empty palette section");
      definition()["palette_section"] = name;
      return *this;
    }

    /** Name the next C++ parameter, including a mutable reference. */
    FunctionRegistration &
    input(const std::string &id, const std::string &label = {})
    {
      auto       &entry  = definition();
      const auto &inputs = entry.at("inputs");
      if (next_input == inputs.size())
        reject("too many input ports");
      auto &args = entry.at("arguments");
      for (std::size_t i = 0; i < next_input; ++i)
        if (args.at(inputs[i].get<std::size_t>()).at("port_id") == id)
          reject("duplicate input ID " + id);
      name_port(args.at(inputs[next_input].get<std::size_t>()), id, label);
      ++next_input;
      return *this;
    }

    /** Override the returned value's default ID and label exactly once. */
    FunctionRegistration &
    output(const std::string &id, const std::string &label = {})
    {
      auto &entry = definition();
      if (NodeObject::initializers.at(key).node_type ==
            NodeType::void_function ||
          output_named)
        reject("no return value left to name");
      name_port(entry.at("arguments").at(0), id, label);
      output_named = true;
      return *this;
    }

  private:
    /** A failed setter must leave the ID available for a fresh declaration. */
    [[noreturn]] void
    reject(const std::string &reason)
    {
      const auto id = std::exchange(key, {});
      NodeObject::initializers.erase(id);
      throw std::invalid_argument(id + ": " + reason);
    }

    json &
    definition() const
    {
      return NodeObject::initializers.at(key).json_serializer;
    }

    void
    name_port(json &port, const std::string &id, const std::string &label)
    {
      if (id.empty())
        reject("empty port ID");
      port["port_id"] = id;
      port["name"]    = label.empty() ? id : label;
    }

    std::string key;
    std::size_t next_input   = 0;
    bool        output_named = false;
  };



  /** Deduce the signature of a free function, lambda or std::function. */
  template <typename Callable>
  inline FunctionRegistration
  register_function(const std::string &id, Callable callable)
  {
    return FunctionRegistration(id, std::function{std::move(callable)});
  }



  template <typename ReturnType, typename... Args>
  inline void
  NodeObject::register_function(std::function<ReturnType(Args...)> ptr,
                                std::vector<std::string>           arg_names,
                                RegistryMetadata                   metadata)
  {
    if (arg_names.size() != sizeof...(Args) + 1 || arg_names.front().empty())
      throw std::invalid_argument(
        "Expected operation ID and one ID per input.");
    const auto &id           = arg_names.front();
    auto        registration = coral::register_function(id, std::move(ptr));
    for (std::size_t i = 1; i < arg_names.size(); ++i)
      registration.input(arg_names[i]);
    if constexpr (!std::is_void_v<ReturnType>)
      registration.output(metadata.output_name);
    try
      {
        set_registry_metadata(initializers.at(id), metadata);
      }
    catch (const std::invalid_argument &)
      {
        initializers.erase(id);
        throw;
      }
  }



  template <typename ReturnType, typename... Args>
  inline void
  NodeObject::register_function(ReturnType (*ptr)(Args...),
                                std::vector<std::string> arg_names,
                                RegistryMetadata         metadata)
  {
    std::function<ReturnType(Args...)> func = ptr;
    register_function(func, arg_names, metadata);
  }



  template <typename Lambda>
  inline void
  NodeObject::register_function(Lambda                   func,
                                std::vector<std::string> arg_names,
                                RegistryMetadata         metadata)
  {
    auto f = std::function{func};
    register_function(f, arg_names, metadata);
  }



  template <typename T>
  inline auto
  NodeObject::get_shared() -> std::shared_ptr<T>
  {
    if (!ready())
      throw std::runtime_error("Object is not ready.");
    using type = std::remove_cv_t<std::remove_reference_t<T>>;
    std::shared_ptr<type> ptr;

    if (hash() != detail::hash<type>())
      {
        const auto it = initializer.ancestor_casters.find(detail::hash<type>());
        if (it == initializer.ancestor_casters.end())
          throw std::runtime_error("Cannot cast object of type " + type_name() +
                                   " to object of type " +
                                   boost::core::type_name<type>() + ".");
        auto new_object = it->second(object);
        if (!(new_object && *new_object))
          throw std::runtime_error("New object does not have value.");
        if (!(detail::hash(new_object) == detail::hash<type>()))
          throw std::runtime_error("New object does not have the right hash.");
        const auto cast_ptr =
          new_object->template try_cast<std::shared_ptr<type>>();
        if (cast_ptr == nullptr)
          throw std::runtime_error("Could not cast converted object to " +
                                   std::string(boost::core::type_name<type>()));
        ptr = *cast_ptr;
      }
    else
      {
        const auto cast_ptr =
          object->template try_cast<std::shared_ptr<type>>();
        if (cast_ptr == nullptr)
          throw std::runtime_error(
            "Could not cast object to shared pointer of type " +
            std::string(boost::core::type_name<type>()) +
            " from object of type " + boost::core::demangle(detail::type_identifier(object->type()).c_str()) +
            ".");
        ptr = *cast_ptr;
      }
    return ptr;
  }



  template <typename T>
  inline T &
  NodeObject::get()
  {
    if (!ready())
      throw std::runtime_error("Object is not ready.");
    return *(get_shared<T>());
  }



  template <typename T>
  inline const T &
  NodeObject::get() const
  {
    if (!ready())
      throw std::runtime_error("Object is not ready.");
    return *(get_shared<T>());
  }



  template <typename T>
  inline std::shared_ptr<const T>
  NodeObject::get_shared() const
  {
    if (!ready())
      throw std::runtime_error("Object is not ready.");
    using type = std::remove_cv_t<std::remove_reference_t<T>>;
    std::shared_ptr<const type> ptr;
    if (hash() != detail::hash<type>())
      {
        const auto it = initializer.ancestor_casters.find(detail::hash<type>());
        if (it == initializer.ancestor_casters.end())
          throw std::runtime_error("Cannot cast object of type " + type_name() +
                                   " to object of type " +
                                   boost::core::type_name<type>() + ".");
        auto new_object = it->second(object);
        if (!(new_object && *new_object))
          throw std::runtime_error("New object does not have value.");
        if (!(detail::hash(new_object) == detail::hash<type>()))
          throw std::runtime_error("New object does not have the right hash.");
        const auto cast_ptr =
          new_object->template try_cast<std::shared_ptr<type>>();
        if (cast_ptr == nullptr)
          throw std::runtime_error("Could not cast converted object to " +
                                   std::string(boost::core::type_name<type>()));
        ptr = *cast_ptr;
      }
    else
      {
        const auto cast_ptr =
          object->template try_cast<std::shared_ptr<type>>();
        if (cast_ptr == nullptr)
          throw std::runtime_error(
            "Could not cast object to shared pointer of type " +
            std::string(boost::core::type_name<type>()) +
            " from object of type " + boost::core::demangle(detail::type_identifier(object->type()).c_str()) +
            ".");
        ptr = *cast_ptr;
      }
    return ptr;
  }



  template <typename T>
  inline NodeObject &
  NodeObject::operator=(std::shared_ptr<T> data)
  {
    if (!(object && *object))
      {
        *this = NodeObject(data);
        return *this;
      }
    // Check that we store a compatible type first.
    // Check that detail::hash<T>() is contained in hash().
    const auto my_hash = hash();
    const auto type_id = detail::hash<T>();
    if (my_hash.find(type_id) != 0)
      throw std::runtime_error(
        "Object type does not match. My hash is " + my_hash +
        " and the object hash is " + type_id +
        ". They should at least start with the same characters.");
    *this = NodeObject(data);
    return *this;
  }



  template <typename T>
  inline NodeObject &
  NodeObject::operator=(const T &data)
  {
    *this = NodeObject(std::make_shared<T>(data));
    return *this;
  }



  namespace detail
  {
    std::shared_ptr<entt::meta_any> &
    meta_any_ref(NodeObject &node);

    const std::shared_ptr<entt::meta_any> &
    meta_any_ref(const NodeObject &node);
  } // namespace detail
} // namespace coral
#if defined(CORAL_HEADER_ONLY) && CORAL_HEADER_ONLY
#  include "coral_implementation.h"
#endif
#endif
