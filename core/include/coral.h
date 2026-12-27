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
 * @file
 * Coral C++ node, port and registration APIs.
 * See the [plugin guide](https://github.com/2listic/coral-cpp/blob/main/doc/ports.md)
 * for the mapping from C++ declarations to named workflow ports.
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

      const auto        name = type.name();
      const std::string base(name.empty() ? type.info().name() : name);
      return base;
    }



  } // namespace detail

  namespace detail
  {
    /** \cond INTERNAL */
    /**
     * Resolve T's public ID without registering storage. Looking up the
     * reflected name of T here would mistake a shared handle for the
     * storage registered earlier for its pointee.
     */
    template <typename T>
    inline std::string
    type_key()
    {
      using Value = std::remove_cv_t<std::remove_reference_t<T>>;
      const std::lock_guard<std::mutex> lock(type_aliases_mutex());
      const auto it = type_aliases().find(typeid(Value).hash_code());
      return it != type_aliases().end() ?
               it->second :
               std::string(entt::type_id<Value>().name());
    }

    template <typename T>
    inline auto
    hash() -> std::string
    {
      using underlying_type = std::remove_cv_t<std::remove_reference_t<T>>;
      using stored_type     = std::shared_ptr<underlying_type>;
      const auto  base_identifier = type_key<T>();
      const char *type_name_ptr   = store_identifier(base_identifier);
      const auto  type_id         = entt::hashed_string{type_name_ptr}.value();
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
     * Literal with a configurable value and a typed output.
     */
    elementary_constructor,

    /**
     * Registered constructor without parameters.
     */
    empty_constructor,

    /**
     * Registered constructor with one or more parameters.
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
      /** Optional executor lock shared by all nodes using the same key. */
      std::shared_ptr<std::recursive_mutex> execution_mutex;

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
    std::string operation;
    std::string display_name;
    std::string variant_name;
    std::string description;
    /** Canonical owning class for method-like function registrations. */
    std::string class_name;
    /** Canonical logical method name for method-like registrations. */
    std::string method_name;
  };

  inline void
  set_registry_metadata(detail::NodeObjectInitializer &initializer,
                        const RegistryMetadata        &metadata)
  {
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
   * Bind inputs before invoking operator() on a constructor or operation.
   * A literal can already hold a value. Read a callable's return value
   * through get_output() using its position in descriptor().outputs.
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
     * Copy a value of a registered type into a new node.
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
     * Look up an exact registered ID. Use make_string() for literal text.
     */
    NodeObject(const char *hash_str);

    /**
     * Return the native registry keyed by type ID. Each definition lists
     * its arguments and the argument indices in input and output order.
     * The backend publishes named port maps to workflow clients.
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

    /** Release registered plugin callbacks before unloading the plugin. */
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
     * Invoke the registered executor with the bound inputs.
     * @return Whether the executor supplied storage for this node.
     * @throws std::runtime_error for an unavailable constructor, missing
     * shared ownership or an unready input. Executor exceptions propagate.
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
     * Register a type only as a value that can be produced by an operation.
     * No constructor node is added to the registry.
     */
    template <typename T>
    static auto
    register_output_type() -> detail::NodeObjectInitializer &;

    /**
     * Register a default-constructible literal with a result output.
     * Strings retain their text. Other types use nlohmann::json to parse
     * and serialize the value. The backend exposes the literal value as
     * a configuration input in its public registry.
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
     * registered is registered as abstract; a later register_constructor()
     * keeps the inheritance information.
     *
     * @code
     * register_constructor<A, unsigned int>().input("degree");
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
     * Share ownership of the stored object or a registered base.
     *
     * Will throw if the object is not ready, or if the stored object is not
     * of the requested type.
     */
    template <typename T>
    auto
    get_shared() -> std::shared_ptr<T>;

    /**
     * Get a writable reference to the stored object.
     */
    template <typename T>
    T &
    get();

    /**
     * Get a const reference to the stored object.
     */
    template <typename T>
    const T &
    get() const;

    /**
     * Return the output at position @p index in descriptor().outputs.
     * A constructor returns its own node. An operation can expose a result
     * slot before its value is ready or forward a mutable input.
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
     * Return the input at position @p index in descriptor().inputs.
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
     * Return the registered type ID, including the operation ID for a callable.
     */
    std::string
    hash() const;

    /**
     * Return true if @p type identifies this object's own type or one of
     * its registered ancestors (see register_base).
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

    friend class Registration;

    /** Resolve parameter types before reserving an operation ID. */
    template <typename T, typename... Args>
    static auto
    register_signature(const std::string &operation_id)
      -> detail::NodeObjectInitializer &;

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
                 const std::string             &name)
    {
      static_assert(!std::is_reference_v<Result>,
                    "Wrap reference returns in an explicitly owned handle.");
      init.node_type                    = kind;
      init.json_serializer["node_type"] = magic_enum::enum_name(kind);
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
    auto it = initializers.find(hash_str);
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
  NodeObject::register_signature(const std::string &operation_id)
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
        arg["port_id"]         = "";
        arg["name"]            = "";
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
   * Serialize a node to its native JSON representation.
   */
  void
  to_json(json &j, const NodeObjectPtr &obj);

  /**
   * Reconstruct a node from native JSON using the current registry.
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
   * Bind each input of @p node in descriptor order. Each pair identifies
   * an upstream node and the ordinal passed to its get_output() method.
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
   * Name ports and describe an operation during single-threaded registration.
   * The registry owns the executor. Discovery and node construction reject
   * unnamed ports. No work is deferred to a destructor.
   */
  class Registration
  {
  public:
    Registration(const Registration &) = delete;
    Registration &
    operator=(const Registration &) = delete;

    /**
     * Serialize invocations sharing a named resource in this process.
     * Plugins must link to the same shared core. The lock is recursive on
     * the calling thread, spans the executor call and is released on error.
     * Declare at most one nonempty name per operation. This runtime policy
     * is independent of the node's ports and its serialized description.
     */
    Registration &
    mutex(const std::string &name);

    /** Label the palette entry without changing its stable key. */
    Registration &
    display_name(const std::string &name)
    {
      definition()["display_name"] = name;
      return *this;
    }

    /** Explain the operation to users and discovery clients. */
    Registration &
    description(const std::string &text)
    {
      definition()["description"] = text;
      return *this;
    }

    /** Select a palette section independently of the overload family. */
    Registration &
    category(const std::string &name)
    {
      if (name.empty())
        reject("empty palette section");
      definition()["palette_section"] = name;
      return *this;
    }

    /** Group concrete IDs under a single palette entry. */
    Registration &
    overload(const std::string &group, const std::string &variant)
    {
      auto &entry = definition();
      if (group.empty() || variant.empty() || entry.contains("variant_name"))
        reject("expected one nonempty overload group and variant");
      entry["overload_group"] = group;
      entry["variant_name"]   = variant;
      return *this;
    }

    /** Reuse descriptions and logical method identities in generated plugins.
     */
    Registration &
    metadata(const RegistryMetadata &fields)
    {
      if (definition().contains("overload_group") &&
          !fields.variant_name.empty())
        reject("conflicting overload metadata");
      set_registry_metadata(NodeObject::initializers.at(key), fields);
      return *this;
    }

    /** Name the object on which a member function is invoked. */
    Registration &
    receiver(const std::string &id, const std::string &label = {})
    {
      if (!needs_receiver)
        reject("no receiver left to name");
      needs_receiver = false;
      return input(id, label);
    }

    /** Name the next C++ parameter. Mutable references also publish an output.
     */
    Registration &
    input(const std::string &id, const std::string &label = {})
    {
      if (needs_receiver)
        reject("name the method receiver before its inputs");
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

    /** Name the constructed object or returned value. Defaults to result. */
    Registration &
    output(const std::string &id, const std::string &label = {})
    {
      if (!result_slot)
        reject("no result left to name");
      name_port(definition().at("arguments").at(*result_slot), id, label);
      result_slot.reset();
      return *this;
    }

  private:
    Registration(std::string id, bool receiver, std::optional<std::size_t> slot)
      : key(std::move(id))
      , needs_receiver(receiver)
      , result_slot(slot)
    {}

    [[noreturn]] void
    reject(const std::string &reason)
    {
      const auto id   = std::exchange(key, {});
      auto      &init = NodeObject::initializers.at(id);
      // A type can already be referenced by derived classes or factories.
      // Keep that type and its casts, dropping only the failed constructor.
      if (init.node_type == NodeType::constructor ||
          init.node_type == NodeType::empty_constructor)
        {
          auto &entry        = init.json_serializer;
          init.node_type     = NodeType::output_only;
          entry["node_type"] = "output_only";
          for (const auto *field : {"arguments", "inputs", "outputs"})
            entry[field] = json::array();
          init.executor = {};
          init.execution_mutex.reset();
        }
      else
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

    std::string                key;
    std::size_t                next_input = 0;
    bool                       needs_receiver;
    std::optional<std::size_t> result_slot;

    template <typename T, typename... Args>
    friend Registration
    register_constructor(const std::string &);

    template <typename Callable>
    friend Registration
    register_function(const std::string &, Callable);

    template <typename T, typename R, typename... Args>
    friend Registration
    register_method(const std::string &, R (T::*)(Args...));
    template <typename T, typename R, typename... Args>
    friend Registration
    register_method(const std::string &, R (T::*)(Args...) const);
    template <typename T, typename R, typename... Args>
    friend Registration
    register_shared_method(const std::string &, R (T::*)(Args...));
    template <typename T, typename R, typename... Args>
    friend Registration
    register_shared_method(const std::string &, R (T::*)(Args...) const);

    template <typename T, typename... Args>
    static Registration
    construct(const std::string &id)
    {
      const auto current = detail::type_key<T>();
      if (id.empty() || id.starts_with("__"))
        throw std::invalid_argument("Expected a non-reserved constructor ID.");
      if (id != current)
        {
          if (NodeObject::initializers.count(current) ||
              NodeObject::initializers.count(id))
            throw std::invalid_argument("Cannot rebind registered type " +
                                        current + " to " + id);
          detail::set_type_alias<T>(id);
        }
      auto &init     = NodeObject::register_signature<T, Args...>("");
      init.node_type = sizeof...(Args) == 0 ? NodeType::empty_constructor :
                                              NodeType::constructor;
      init.json_serializer["node_type"] = magic_enum::enum_name(init.node_type);
      NodeObject::add_constructor_result(init);
      init.executor = [](const NodeObjectPtr &,
                         const std::vector<NodeObjectPtr> &args) {
        if (args.size() != sizeof...(Args))
          throw std::runtime_error("Wrong number of constructor arguments.");
        return std::apply(
          [](auto &&...values) {
            return std::make_shared<entt::meta_any>(
              std::make_shared<T>(*values...));
          },
          detail::cast_args<Args...>(args));
      };
      return Registration(id, false, sizeof...(Args));
    }

    template <typename R, typename... Args>
    static Registration
    function(const std::string &id, std::function<R(Args...)> ptr)
    {
      return install<R, Args...>(id,
                                 std::move(ptr),
                                 std::is_void_v<R> ? NodeType::void_function :
                                                     NodeType::function);
    }

    template <typename Receiver, typename R, typename... Args, typename Method>
    static Registration
    method(const std::string &id, Method ptr)
    {
      constexpr bool read_only =
        std::is_const_v<std::remove_reference_t<Receiver>>;
      constexpr auto kind =
        std::is_void_v<R> ?
          (read_only ? NodeType::void_const_method : NodeType::void_method) :
          (read_only ? NodeType::const_method : NodeType::method);
      return install<R, Receiver, Args...>(id, ptr, kind);
    }

    // Method results follow the receiver. Free function results precede inputs.
    template <typename R, typename... Args, typename Callable>
    static Registration
    install(const std::string &id, Callable ptr, NodeType kind)
    {
      if (id.empty() || id.starts_with("__") || !ptr)
        throw std::invalid_argument(
          "Expected a non-reserved operation ID and callable.");
      constexpr bool member = std::is_member_function_pointer_v<Callable>;
      if constexpr (std::is_void_v<R>)
        {
          auto &init = NodeObject::register_signature<Callable, Args...>(id);
          NodeObject::set_executor<R, Args...>(init, ptr, kind, id);
          return Registration(id, member, std::nullopt);
        }
      else
        {
          NodeObject::register_output_type<R>();
          auto &init = result_signature<Callable, R, Args...>(id);
          constexpr unsigned int slot = member ? 1 : 0;
          NodeObject::set_output_only(init, slot);
          auto &port      = init.json_serializer.at("arguments").at(slot);
          port["port_id"] = "result";
          port["name"]    = "result";
          NodeObject::set_executor<R, Args...>(init, ptr, kind, id);
          return Registration(id, member, slot);
        }
    }

    template <typename Callable, typename R, typename... Args>
    static auto &
    result_signature(const std::string &id)
    {
      if constexpr (std::is_member_function_pointer_v<Callable>)
        return member_signature<Callable, R, Args...>(id);
      else
        return NodeObject::register_signature<Callable, R &, Args...>(id);
    }

    template <typename Callable,
              typename R,
              typename Receiver,
              typename... Args>
    static auto &
    member_signature(const std::string &id)
    {
      return NodeObject::register_signature<Callable, Receiver, R &, Args...>(
        id);
    }
  };

  /**
   * Register the constructor for T. Its ID is also the type of the object.
   * Set a stable ID before referring to T in any other declaration.
   */
  template <typename T, typename... Args>
  inline Registration
  register_constructor(const std::string &id)
  {
    return Registration::construct<T, Args...>(id);
  }

  /** Construct a type with its existing canonical ID. */
  template <typename T, typename... Args>
  inline Registration
  register_constructor()
  {
    return register_constructor<T, Args...>(detail::type_key<T>());
  }

  /** Deduce a free function, non-generic lambda or std::function signature. */
  template <typename Callable>
  inline Registration
  register_function(const std::string &id, Callable callable)
  {
    return Registration::function(id, std::function{std::move(callable)});
  }

  /** Invoke a mutating member and forward its receiver. */
  template <typename T, typename R, typename... Args>
  inline Registration
  register_method(const std::string &id, R (T::*ptr)(Args...))
  {
    return Registration::method<T &, R, Args...>(id, ptr);
  }

  /** A const member takes a read-only receiver. */
  template <typename T, typename R, typename... Args>
  inline Registration
  register_method(const std::string &id, R (T::*ptr)(Args...) const)
  {
    return Registration::method<const T &, R, Args...>(id, ptr);
  }

  /** Mutate an object through a registered shared handle. */
  template <typename T, typename R, typename... Args>
  inline Registration
  register_shared_method(const std::string &id, R (T::*ptr)(Args...))
  {
    return Registration::method<std::shared_ptr<T> &, R, Args...>(id, ptr);
  }

  /** Inspect an object through a registered shared handle. */
  template <typename T, typename R, typename... Args>
  inline Registration
  register_shared_method(const std::string &id, R (T::*ptr)(Args...) const)
  {
    return Registration::method<const std::shared_ptr<T> &, R, Args...>(id,
                                                                        ptr);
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
            " from object of type " +
            boost::core::demangle(
              detail::type_identifier(object->type()).c_str()) +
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
            " from object of type " +
            boost::core::demangle(
              detail::type_identifier(object->type()).c_str()) +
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
