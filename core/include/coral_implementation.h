#ifndef CORAL_IMPLEMENTATION_H
#define CORAL_IMPLEMENTATION_H

#include "coral.h"

#if defined(CORAL_HEADER_ONLY) && CORAL_HEADER_ONLY
#  define CORAL_IMPL_INLINE inline
#else
#  define CORAL_IMPL_INLINE
#endif

namespace coral
{
  CORAL_IMPL_INLINE
  NodeObject::NodeObject(const std::shared_ptr<entt::meta_any> &data)
    : NodeObject(detail::hash(data))
  {}

  CORAL_IMPL_INLINE
  NodeObject::NodeObject(const std::string &hash_str)
  {
    const auto it = initializers.find(hash_str);
    if (it == initializers.end())
      throw std::runtime_error("Unknown node ID: " + hash_str);
    initializer = it->second;
    initialize_arguments();
    setup_network_if_needed();
  }

  CORAL_IMPL_INLINE
  NodeObject::NodeObject(const char *hash_str)
    : NodeObject(std::string(hash_str))
  {}

  CORAL_IMPL_INLINE void
  NodeObject::clear_registry()
  {
    initializers.clear();
    network_interface_builder = {};
    network_type_hash.clear();
    entt::locator<entt::meta_ctx>::reset();
  }

  namespace detail
  {
    /** Publish derived metadata without changing registered storage. */
    CORAL_IMPL_INLINE void
    publish_ports(json &definition, const NodeDescriptor &ports)
    {
      // Publish the result type's conversions after registration is
      // complete, including bases registered after the producer.
      for (const auto &port : ports.outputs)
        if (!port.bases.empty())
          definition["arguments"][port.argument]["bases"] = port.bases;
      for (const auto &port : ports.inputs)
        {
          auto &arg = definition["arguments"][port.argument];
          // The native argument table shares pass-through metadata in both
          // directions. A minimum there would require an output consumer.
          if (arg["connection_type"] == "input" &&
              !arg.contains("configuration_path") &&
              !arg.contains("min_connections"))
            arg["min_connections"] = 1;
        }
    }
  } // namespace detail

  CORAL_IMPL_INLINE auto
  NodeObject::get_registry() -> json
  {
    json registry;
    for (const auto &[hash_str, initializer] : NodeObject::initializers)
      {
        auto &definition = registry[hash_str];
        definition       = initializer.json_serializer;
        const auto ports = describe(definition);
        detail::publish_ports(definition, ports);
      }
    return registry;
  }



  CORAL_IMPL_INLINE auto
  NodeObject::is_network_type(const std::string &hash_str) -> bool
  {
    return !network_type_hash.empty() && hash_str == network_type_hash;
  }



  CORAL_IMPL_INLINE auto
  NodeObject::build_network_interface(
    const std::shared_ptr<entt::meta_any> &value) -> detail::NodeInterface
  {
    if (!network_interface_builder)
      return {};
    if (!value || !*value)
      throw std::runtime_error("Network node requires a workflow value.");
    return network_interface_builder(value);
  }



  CORAL_IMPL_INLINE void
  NodeObject::override_interface(const json &arguments,
                                 const json &inputs,
                                 const json &outputs)
  {
    slog_debug(
      "Overriding node interface for '%s': %zu args, %zu inputs, %zu outputs",
      initializer.type_name.c_str(),
      arguments.size(),
      inputs.size(),
      outputs.size());
    initializer.json_serializer["arguments"] = arguments;
    initializer.json_serializer["inputs"]    = inputs;
    initializer.json_serializer["outputs"]   = outputs;
    initialize_arguments();
  }



  CORAL_IMPL_INLINE auto
  NodeObject::ready() const -> bool
  {
    return object && (*object);
  }



  CORAL_IMPL_INLINE void
  NodeObject::parse_string(const std::string &value_str)
  {
    if (initializer.parse_string)
      {
        // Avoid logging full payloads (they can be huge); just trace metadata.
        slog_debug("Parsing value for '%s' (size=%zu)",
                   initializer.type_name.c_str(),
                   value_str.size());
        object = initializer.parse_string(value_str);
      }
    else
      {
        throw std::runtime_error(
          "No parse_string function is available for this type.");
      }
  }



  CORAL_IMPL_INLINE auto
  NodeObject::to_string() const -> std::string
  {
    if (initializer.to_string)
      {
        if (!ready())
          throw std::runtime_error("Object is not ready for conversion to "
                                   "string. Please call operator() first.");
        return initializer.to_string(object);
      }



    throw std::runtime_error("Unsupported type for JSON conversion");
  }



  CORAL_IMPL_INLINE auto
  NodeObject::operator()() -> bool
  {
    if (node_type() == NodeType::abstract ||
        node_type() == NodeType::output_only)
      throw std::runtime_error(hash() + " has no constructor.");
    std::vector<size_t> not_ready_arguments;
    for (size_t i = 0; i < arguments.size(); ++i)
      {
        if ((arguments_types[i] & ConnectionType::input) ==
            ConnectionType::none)
          continue;
        if (!arguments[i])
          {
            not_ready_arguments.push_back(i);
            continue;
          }
        if (!arguments[i]->ready())
          {
            not_ready_arguments.push_back(i);
          }
      }
    if (!not_ready_arguments.empty())
      {
        std::string error_msg =
          "Arguments are not ready or connected. Not ready argument indices: ";
        for (size_t i = 0; i < not_ready_arguments.size(); ++i)
          {
            error_msg += std::to_string(not_ready_arguments[i]);
            if (i + 1 < not_ready_arguments.size())
              error_msg += ", ";
          }
        throw std::runtime_error(error_msg);
      }

    if (initializer.node_type == NodeType::elementary_constructor &&
        initializer.to_string && object && *object)
      initializer.json_serializer["value"] = initializer.to_string(object);

    // Execution is only safe when the node is owned by a shared_ptr.
    NodeObjectPtr self;
    try
      {
        self = shared_from_this();
      }
    catch (const std::bad_weak_ptr &)
      {
        throw std::runtime_error(
          "NodeObject execution requires shared ownership.");
      }
    {
      std::unique_lock<std::recursive_mutex> lock;
      if (initializer.execution_mutex)
        lock = std::unique_lock(*initializer.execution_mutex);
      object = initializer.executor(self, arguments);
    }
    // A native network owns its child graph, including its bound results.
    // Re-parsing it here would discard those bindings and rebuild user objects.
    if (initializer.node_type != NodeType::network &&
        initializer.json_serializer.contains("value") &&
        initializer.parse_string)
      {
        const auto &value = initializer.json_serializer["value"];
        if (value.is_string())
          object = initializer.parse_string(value.get<std::string>());
        else
          object = initializer.parse_string(value.dump());
      }
    return object.operator bool();
  }



  CORAL_IMPL_INLINE void
  NodeObject::set_arguments(const std::vector<NodeObjectPtr> &args)
  {
    if (args.size() != ports.inputs.size())
      throw std::invalid_argument("Expected one value for each input port.");
    for (unsigned int i = 0; i < args.size(); ++i)
      bind_input(i, args[i]);
  }



  CORAL_IMPL_INLINE NodeDescriptor
  NodeObject::describe(const json &definition)
  {
    NodeDescriptor result;
    result.type      = definition.at("type");
    const auto &args = definition.at("arguments");
    for (const bool input : {true, false})
      {
        auto                 &ports = input ? result.inputs : result.outputs;
        std::set<std::string> ids;
        for (const int index : definition.at(input ? "inputs" : "outputs"))
          {
            if (index < 0 || index >= static_cast<int>(args.size()))
              throw std::runtime_error(result.type +
                                       ": invalid argument index " +
                                       std::to_string(index));
            const auto    &arg = args.at(index);
            PortDescriptor port;
            port.argument = index;
            port.name     = arg.at("name").get<std::string>();
            port.type     = arg.at("type");
            port.id       = arg.at("port_id").get<std::string>();
            if (port.id.empty())
              throw std::runtime_error(result.type + ": missing port ID");
            if (!ids.insert(port.id).second)
              throw std::runtime_error(result.type + ": duplicate port ID " +
                                       port.id);
            if (!input)
              {
                const auto type = initializers.find(port.type);
                if (arg.contains("bases"))
                  port.bases = arg.at("bases").get<std::vector<std::string>>();
                else if (type != initializers.end())
                  port.bases = type->second.json_serializer.value(
                    "bases", std::vector<std::string>{});
                if (arg.at("connection_type") == "pass_through")
                  {
                    auto it = std::find_if(result.inputs.begin(),
                                           result.inputs.end(),
                                           [index](const auto &p) {
                                             return p.argument == index;
                                           });
                    if (it == result.inputs.end())
                      throw std::runtime_error(result.type +
                                               ": missing pass-through input " +
                                               port.id);
                    port.passthrough_input = it - result.inputs.begin();
                  }
              }
            ports.push_back(std::move(port));
          }
      }
    return result;
  }

  CORAL_IMPL_INLINE void
  NodeObject::initialize_arguments()
  {
    ports            = describe(initializer.json_serializer);
    const auto &args = initializer.json_serializer.at("arguments");
    // A constructor stores the value in this node. Its final output
    // descriptor is not an argument passed to the C++ constructor.
    arguments.assign(args.size() - (constructs_object() ? 1 : 0), nullptr);
    arguments_types.clear();
    for (const auto &arg : args)
      arguments_types.push_back(magic_enum::enum_cast<ConnectionType>(
                                  arg.at("connection_type").get<std::string>())
                                  .value());
    input_bound.assign(ports.inputs.size(), false);
    for (const auto &port : ports.outputs)
      if (!constructs_object() || port.passthrough_input)
        arguments[port.argument] = std::make_shared<NodeObject>(port.type);
  }



  CORAL_IMPL_INLINE void
  NodeObject::setup_network_if_needed()
  {
    const auto &type = initializer.json_serializer.at("type");
    if (!NodeObject::is_network_type(type.get<std::string>()))
      return;

    if (ready())
      {
        const auto iface = NodeObject::build_network_interface(object);
        if (!iface.arguments.empty() || !iface.inputs.empty() ||
            !iface.outputs.empty())
          {
            slog_debug("Applying dynamic network interface for '%s'",
                       initializer.type_name.c_str());
            override_interface(iface.arguments, iface.inputs, iface.outputs);
          }
      }
  }



  CORAL_IMPL_INLINE void
  NodeObject::bind_inputs(
    const std::vector<std::pair<NodeObjectPtr, unsigned int>> &inputs)
  {
    if (inputs.size() != ports.inputs.size())
      throw std::runtime_error(
        "Wrong number of inputs: " + std::to_string(inputs.size()) +
        " instead of " + std::to_string(ports.inputs.size()) + ".");

    for (unsigned int i = 0; i < inputs.size(); ++i)
      bind_input(i, inputs[i].first->get_output(inputs[i].second));
  }



  CORAL_IMPL_INLINE NodeObjectPtr
  NodeObject::get_output(const unsigned int index)
  {
    if (!(index < ports.outputs.size()))
      throw std::runtime_error("Index out of bounds.");
    if (constructs_object() && !is_passthrough_output(index))
      return shared_from_this();
    return arguments[ports.outputs[index].argument];
  }



  CORAL_IMPL_INLINE bool
  NodeObject::is_input_bound(const unsigned int index) const
  {
    if (!(index < ports.inputs.size()))
      throw std::runtime_error(
        "Index out of bounds: you asked for input " + std::to_string(index) +
        ", but there are " + std::to_string(ports.inputs.size()) +
        " inputs: " + initializer.json_serializer.dump(2));
    return input_bound[index];
  }



  CORAL_IMPL_INLINE bool
  NodeObject::is_passthrough_input(const unsigned int index) const
  {
    if (!(index < ports.inputs.size()))
      throw std::runtime_error(
        "Index out of bounds: you asked for input " + std::to_string(index) +
        ", but there are " + std::to_string(ports.inputs.size()) +
        " inputs: " + initializer.json_serializer.dump(2));
    const auto arg_id = ports.inputs[index].argument;
    if (!(arg_id >= 0 && arg_id < static_cast<int>(arguments_types.size())))
      throw std::runtime_error("Input argument index out of bounds.");
    return (arguments_types[arg_id] & ConnectionType::pass_through) ==
           ConnectionType::pass_through;
  }



  CORAL_IMPL_INLINE bool
  NodeObject::has_unbound_inputs() const
  {
    for (unsigned int i = 0; i < ports.inputs.size(); ++i)
      if (!is_input_bound(i))
        return true;
    return false;
  }



  CORAL_IMPL_INLINE NodeObjectPtr
  NodeObject::get_input(const unsigned int index)
  {
    if (!(index < ports.inputs.size()))
      throw std::runtime_error(
        "Index out of bounds: you asked for input " + std::to_string(index) +
        ", but there are " + std::to_string(ports.inputs.size()) +
        " inputs: " + initializer.json_serializer.dump(2));
    return arguments[ports.inputs[index].argument];
  }



  CORAL_IMPL_INLINE void
  NodeObject::bind_input(const unsigned int index, const NodeObjectPtr &value)
  {
    if (!(index < ports.inputs.size()))
      throw std::runtime_error(
        "Index out of bounds: you asked for input " + std::to_string(index) +
        ", but there are " + std::to_string(ports.inputs.size()) +
        " inputs: " + initializer.json_serializer.dump(2));
    if (!value)
      throw std::runtime_error("Cannot bind input to null.");
    if (const auto mismatch = input_type_mismatch(index, *value))
      throw TypeMismatchException(*mismatch);
    arguments[ports.inputs[index].argument] = value;
    input_bound[index]              = true;
  }



  CORAL_IMPL_INLINE const json &
  NodeObject::get_info() const
  {
    auto &j = initializer.json_serializer;
    if (initializer.to_string && object && *object)
      {
        const std::string value_str = initializer.to_string(object);
        if (initializer.node_type == NodeType::network)
          {
            j["value"] = json::parse(value_str);
          }
        else
          {
            j["value"] = value_str;
          }
      }
    return j;
  }



  CORAL_IMPL_INLINE std::string
                    NodeObject::hash() const
  {
    if (object.operator bool() && (*object))
      {
        // The object is initialized. Check if this is consistent with
        // the initializer, and return its hash.
        const auto object_hash = detail::hash(object);
        const auto stored_hash =
          std::string(initializer.json_serializer.at("type"));
        const auto node_type =
          initializer.json_serializer.value("node_type", "");
        if (node_type == "function" || node_type == "void_function" ||
            node_type == "method" || node_type == "const_method" ||
            node_type == "void_method" || node_type == "void_const_method")
          return stored_hash;
        if (stored_hash.find(object_hash) != 0)
          throw std::runtime_error(
            "Object type does not match: we store " + stored_hash +
            ", and cannot set this object equal to " + object_hash +
            ". The two hashes should at least start with the same characters.");
        return stored_hash;
      }
    return initializer.json_serializer.at("type");
  }



  CORAL_IMPL_INLINE bool
  NodeObject::is_compatible_with(const std::string &type) const
  {
    return hash() == type || initializer.ancestor_casters.count(type) > 0;
  }



  CORAL_IMPL_INLINE std::string
                    NodeObject::type_name() const
  {
    return initializer.type_name;
  }



  CORAL_IMPL_INLINE NodeType
  NodeObject::node_type() const
  {
    return magic_enum::enum_cast<NodeType>(
             initializer.json_serializer.at("node_type").get<std::string>())
      .value();
  }



  CORAL_IMPL_INLINE size_t
  NodeObject::n_arguments() const
  {
    return initializer.json_serializer["arguments"].size();
  }



  CORAL_IMPL_INLINE size_t
  NodeObject::n_inputs() const
  {
    return ports.inputs.size();
  }



  CORAL_IMPL_INLINE size_t
  NodeObject::n_outputs() const
  {
    return ports.outputs.size();
  }



  CORAL_IMPL_INLINE std::string
                    NodeObject::get_qualified_id() const
  {
    const auto &j = initializer.json_serializer;
    return j.contains("qualified_id") ? j["qualified_id"].get<std::string>() :
                                        std::string();
  }



  CORAL_IMPL_INLINE void
  NodeObject::set_qualified_id(const std::string &id)
  {
    initializer.json_serializer["qualified_id"] = id;
  }



  CORAL_IMPL_INLINE bool
  NodeObject::is_passthrough_output(const unsigned int index) const
  {
    if (!(index < ports.outputs.size()))
      throw std::runtime_error("Index out of bounds.");
    return ports.outputs[index].passthrough_input.has_value();
  }



  CORAL_IMPL_INLINE std::optional<std::string>
                    NodeObject::input_type_mismatch(const unsigned int index,
                                  const NodeObject  &value) const
  {
    const auto &port     = ports.inputs.at(index);
    const auto &expected = port.type;
    const auto  actual   = value.hash();
    if (actual == expected || value.is_compatible_with(expected))
      return std::nullopt;
    return "Input " + std::to_string(index) + " '" + port.name + "' of '" +
           hash() + "' expects '" + expected + "', got '" + actual + "'.";
  }



  CORAL_IMPL_INLINE void
  NodeObject::set_output_only(detail::NodeObjectInitializer &initializer,
                              unsigned int                   arg_index)
  {
    auto &args = initializer.json_serializer["arguments"];
    if (arg_index >= args.size())
      return;

    args[arg_index]["connection_type"] =
      magic_enum::enum_name(ConnectionType::output);

    auto &inputs = initializer.json_serializer["inputs"];
    for (auto it = inputs.begin(); it != inputs.end();)
      {
        if (it->get<unsigned int>() == arg_index)
          it = inputs.erase(it);
        else
          ++it;
      }



    auto &outputs = initializer.json_serializer["outputs"];
    for (const auto &entry : outputs)
      {
        if (entry.get<int>() == static_cast<int>(arg_index))
          return;
      }
    outputs.push_back(static_cast<int>(arg_index));
  }



  CORAL_IMPL_INLINE void
  to_json(json &j, const NodeObjectPtr &obj)
  {
    j = obj->get_info();
  }



  namespace detail
  {
    CORAL_IMPL_INLINE auto
    validate_and_reorder_network_interface(
      const json                  &args,
      const json                  &inputs,
      const json                  &outputs,
      const detail::NodeInterface &expected_iface)
      -> std::tuple<json, json, json>
    {
      if (!args.is_array() || !inputs.is_array() || !outputs.is_array())
        throw std::runtime_error("Network interface must be arrays.");

      if (args.size() != expected_iface.arguments.size())
        throw std::runtime_error(
          "Network arguments do not match expected size.");

      // Edges address input and output ordinals. Match those ordinals
      // directly, even when the argument table itself has been permuted.
      auto                     reordered_args = expected_iface.arguments;
      std::map<size_t, size_t> binding;
      const auto               match = [&](const json &indices,
                             const json &expected_indices) {
        if (indices.size() != expected_indices.size())
          throw std::runtime_error("Network port count changed.");
        for (size_t i = 0; i < indices.size(); ++i)
          {
            const auto from = indices.at(i).get<size_t>();
            const auto to = expected_indices.at(i).get<size_t>();
            const auto [it, inserted] = binding.emplace(from, to);
            if (from >= args.size() || (!inserted && it->second != to))
              throw std::runtime_error("Invalid network argument binding.");
            const auto &given    = args.at(from);
            auto       &expected = reordered_args.at(to);
            if (!given.contains("port_id") ||
                given.at("port_id") != expected.at("port_id") ||
                given.at("connection_type") != expected.at("connection_type") ||
                given.at("type") != expected.at("type"))
              throw std::runtime_error(
                "Incompatible network port " +
                expected.at("port_id").get<std::string>());
            if (given.contains("name"))
              expected["name"] = given.at("name");
          }
      };
      match(inputs, expected_iface.inputs);
      match(outputs, expected_iface.outputs);
      if (binding.size() != args.size())
        throw std::runtime_error("Incomplete network argument binding.");

      return std::make_tuple(reordered_args,
                             expected_iface.inputs,
                             expected_iface.outputs);
    }
  } // namespace detail

  CORAL_IMPL_INLINE void
  from_json(const json &j, NodeObjectPtr &obj)
  {
    if (!j.contains("type"))
      throw std::runtime_error(
        "The json does not contain a type entry. Bailing out.");
    obj = make_node(j.at("type").get<std::string>());
    // Make sure the hash matches the expected value
    if (j["type"] != obj->hash())
      throw std::runtime_error(
        "The type does not match the expected value: expected " +
        j["type"].dump() + ", got " + obj->hash());

    const auto &reg        = obj->get_info();
    const bool  is_network = NodeObject::is_network_type(obj->hash());

    // If the input JSON contains fields that also exist in the registry
    // description, they must match exactly (except for "value" and
    // "qualified_id", which are allowed to differ when provided).
    for (const auto &[key, val] : j.items())
      {
        if (key == "value" || key == "qualified_id" || key == "name")
          continue;
        if (key == "position" && val.is_object() && val.size() == 2 &&
            val.contains("x") && val.at("x").is_number() && val.contains("y") &&
            val.at("y").is_number())
          continue;
        if (is_network &&
            (key == "arguments" || key == "inputs" || key == "outputs"))
          continue;
        if (key == "arguments" && reg.at(key) != val)
          {
            auto published = reg;
            detail::publish_ports(published, obj->descriptor());
            if (published.at(key) == val)
              continue;
          }
        if (!reg.contains(key))
          throw std::runtime_error("Unknown node field: " + key);
        if (reg.at(key) != val)
          throw std::runtime_error(
            "The json object field '" + key +
            "' does not match the registered value: expected " +
            reg.at(key).dump() + ", got " + val.dump());
      }

    if (j.contains("value"))
      {
        const auto &value = j.at("value");
        if (value.is_string() && !is_network)
          obj->parse_string(value.get<std::string>());
        else if (is_network && value.is_object())
          {
            slog_debug("Parsing network node value as nested JSON object");
            obj->parse_string(value.dump());
          }
        else
          throw std::runtime_error(
            "Expected an object for a network or a string for a literal.");
        if (obj->ready())
          {
            // Refresh serialized value to match the parsed object.
            (void)obj->get_info();
          }
      }

    // Store qualified_id if present in the JSON
    if (j.contains("qualified_id"))
      {
        obj->set_qualified_id(j["qualified_id"].get<std::string>());
      }

    if (is_network)
      {
        const bool has_any_interface = j.contains("arguments") ||
                                       j.contains("inputs") ||
                                       j.contains("outputs");
        const bool has_full_interface = j.contains("arguments") &&
                                        j.contains("inputs") &&
                                        j.contains("outputs");

        const auto &any      = detail::meta_any_ref(*obj);
        const auto  expected = NodeObject::build_network_interface(any);

        if (has_any_interface)
          {
            if (!has_full_interface)
              throw std::runtime_error(
                "Network interface override requires arguments, inputs, and outputs.");
            slog_debug(
              "Applying network interface override (with reordering) for network node");
            auto [reordered_args, reordered_inputs, reordered_outputs] =
              detail::validate_and_reorder_network_interface(j.at("arguments"),
                                                             j.at("inputs"),
                                                             j.at("outputs"),
                                                             expected);
            obj->override_interface(reordered_args,
                                    reordered_inputs,
                                    reordered_outputs);
          }
        else
          {
            slog_debug("Applying default network interface for network node");
            obj->override_interface(expected.arguments,
                                    expected.inputs,
                                    expected.outputs);
          }
      }
  }



  CORAL_IMPL_INLINE void
  connect(NodeObjectPtr                                             &node,
          const std::vector<std::pair<NodeObjectPtr, unsigned int>> &inputs)
  {
    node->bind_inputs(inputs);
  }
} // namespace coral

namespace coral::detail
{
  CORAL_IMPL_INLINE std::shared_ptr<entt::meta_any>                   &
  meta_any_ref(NodeObject &node)
  {
    return node.object;
  }



  CORAL_IMPL_INLINE const std::shared_ptr<entt::meta_any>                         &
  meta_any_ref(const NodeObject &node)
  {
    return node.object;
  }
} // namespace coral::detail

#undef CORAL_IMPL_INLINE

#endif
