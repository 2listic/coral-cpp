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
    auto initializer_it = initializers.find(hash_str);
    if (initializer_it == initializers.end())
      {
        const auto canonical_hash = detail::canonical_type_key(hash_str);
        for (auto it = initializers.begin(); it != initializers.end(); ++it)
          if (detail::canonical_type_key(it->first) == canonical_hash)
            {
              initializer_it = it;
              break;
            }
      }

    if (initializer_it != initializers.end())
      {
        initializer = initializer_it->second;
        if (initializer_it->first != hash_str)
          initializer.json_serializer["type"] = hash_str;
      }
    else
      {
        // If we did not find the hash, this is actually an std::string
        // object-.
        *this = NodeObject(std::make_shared<std::string>(hash_str));
      }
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

  CORAL_IMPL_INLINE auto
  NodeObject::get_registry() -> json
  {
    json registry;
    for (const auto &[hash_str, initializer] : NodeObject::initializers)
      {
        auto &definition = registry[hash_str];
        definition       = initializer.json_serializer;
        const auto ports = describe(definition);
        // Publish the result type's conversions after registration is
        // complete, including bases registered after the producer.
        for (const auto &port : ports.outputs)
          if (port.argument >= 0 && !port.bases.empty())
            definition["arguments"][port.argument]["bases"] = port.bases;
        for (const auto &port : ports.inputs)
          {
            auto &arg = definition["arguments"][port.argument];
            // The legacy adapter shares pass-through metadata in both
            // directions. A minimum there would require an output consumer.
            if (arg["connection_type"] == "input" &&
                !arg.contains("configuration_path") &&
                !arg.contains("min_connections"))
              arg["min_connections"] = 1;
          }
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
    object = initializer.executor(self, arguments);
    // Check if we have to copy back the original value
    if (initializer.json_serializer.contains("value") &&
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
    // An implicit result used to live in the function object. A caller
    // supplying only the inputs keeps the preallocated result slot.
    if (initializer.node_type == NodeType::function &&
        args.size() + 1 == arguments.size())
      {
        std::copy(args.begin(), args.end(), arguments.begin() + 1);
        return;
      }
    if (args.size() != initializer.json_serializer["arguments"].size())
      throw std::runtime_error(
        "Wrong number of arguments: " + std::to_string(args.size()) +
        " instead of " +
        std::to_string(initializer.json_serializer["arguments"].size()) + ".");
    if (arguments_types.size() !=
        initializer.json_serializer["arguments"].size())
      initialize_arguments();
    this->arguments = args;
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
            const bool self = index == -1;
            if (index < (input ? 0 : -1) ||
                index >= static_cast<int>(args.size()))
              throw std::runtime_error(result.type +
                                       ": invalid argument index " +
                                       std::to_string(index));
            const auto    &arg = self ? definition : args.at(index);
            PortDescriptor port;
            port.argument = index;
            port.name     = self ? "self" : arg.at("name").get<std::string>();
            port.type     = arg.at("type");
            port.id       = self ? "self" : arg.value("port_id", port.name);
            if (port.id.empty())
              port.id = "arg-" + std::to_string(index);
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
                if (!self && arg.at("connection_type") == "pass_through")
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
    arguments.assign(args.size(), nullptr);
    arguments_types.clear();
    for (const auto &arg : args)
      arguments_types.push_back(magic_enum::enum_cast<ConnectionType>(
                                  arg.at("connection_type").get<std::string>())
                                  .value());
    input_bound.assign(ports.inputs.size(), false);
    output_bound.assign(ports.outputs.size(), false);
    for (const auto &port : ports.outputs)
      if (port.argument >= 0)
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
    if (ports.outputs[index].argument == -1)
      {
        return shared_from_this(); // Return this object for 'self'
      }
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
  NodeObject::is_output_bound(const unsigned int index) const
  {
    if (!(index < ports.outputs.size()))
      throw std::runtime_error("Index out of bounds.");
    if (ports.outputs[index].argument == -1)
      return true;
    if (is_passthrough_output(index))
      return is_input_bound(*ports.outputs[index].passthrough_input);
    return output_bound[index];
  }



  CORAL_IMPL_INLINE bool
  NodeObject::is_bindable(const unsigned int index) const
  {
    if (!(index < ports.outputs.size()))
      throw std::runtime_error("Index out of bounds.");
    return ports.outputs[index].argument != -1 && !is_passthrough_output(index);
  }



  CORAL_IMPL_INLINE void
  NodeObject::bind_output(const unsigned int index, const NodeObjectPtr &value)
  {
    if (!(index < ports.outputs.size()))
      throw std::runtime_error("Index out of bounds.");
    if (ports.outputs[index].argument == -1)
      throw std::runtime_error("Cannot set output for 'self'.");
    if (is_passthrough_output(index))
      throw std::runtime_error("Cannot bind pass-through output.");
    if (!value)
      throw std::runtime_error("Cannot bind output to null.");

    arguments[ports.outputs[index].argument] = value;
    output_bound[index]              = true;
  }



  CORAL_IMPL_INLINE bool
  NodeObject::has_unbound_inputs() const
  {
    for (unsigned int i = 0; i < ports.inputs.size(); ++i)
      if (!is_input_bound(i))
        return true;
    return false;
  }



  CORAL_IMPL_INLINE bool
  NodeObject::has_unbound_outputs() const
  {
    for (unsigned int i = 0; i < ports.outputs.size(); ++i)
      if (!is_output_bound(i))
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
            try
              {
                j["value"] = json::parse(value_str);
              }
            catch (const std::exception &)
              {
                // Fallback to string if parsing fails for any reason.
                j["value"] = value_str;
              }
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
    if (initializer.node_type == NodeType::function)
      return arguments.front()->is_compatible_with(type);
    return hash() == type || initializer.ancestor_casters.count(type) > 0;
  }



  CORAL_IMPL_INLINE std::string
                    NodeObject::output_hash() const
  {
    if (initializer.node_type == NodeType::function)
      return arguments.front()->hash();
    return hash();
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
    const auto actual   = value.output_hash();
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

      std::vector<int>  provided_to_expected(args.size(), -1);
      std::vector<bool> expected_matched(expected_iface.arguments.size(),
                                         false);

      for (size_t provided_idx = 0; provided_idx < args.size(); ++provided_idx)
        {
          const auto &provided = args[provided_idx];
          if (!provided.contains("type"))
            throw std::runtime_error("Network argument is missing type.");
          if (!provided.contains("connection_type"))
            throw std::runtime_error(
              "Network argument is missing connection_type.");

          for (size_t expected_idx = 0;
               expected_idx < expected_iface.arguments.size();
               ++expected_idx)
            {
              if (expected_matched[expected_idx])
                continue;

              const auto &expected = expected_iface.arguments[expected_idx];

              if (provided.contains("name") && expected.contains("name") &&
                  provided.at("name") == expected.at("name"))
                {
                  if (provided.at("type") != expected.at("type"))
                    throw std::runtime_error(
                      "Network argument '" +
                      provided.at("name").get<std::string>() +
                      "' type does not match expected value.");
                  if (provided.at("connection_type") !=
                      expected.at("connection_type"))
                    throw std::runtime_error(
                      "Network argument '" +
                      provided.at("name").get<std::string>() +
                      "' connection_type does not match expected value.");
                  provided_to_expected[provided_idx] =
                    static_cast<int>(expected_idx);
                  expected_matched[expected_idx] = true;
                  break;
                }

              if (provided.at("type") == expected.at("type") &&
                  provided.at("connection_type") ==
                    expected.at("connection_type"))
                {
                  provided_to_expected[provided_idx] =
                    static_cast<int>(expected_idx);
                  expected_matched[expected_idx] = true;
                  break;
                }
            }

          if (provided_to_expected[provided_idx] == -1)
            throw std::runtime_error(
              "Network argument does not match any expected argument.");
        }

      std::vector<int> expected_to_provided(expected_iface.arguments.size(),
                                            -1);
      for (size_t provided_idx = 0; provided_idx < args.size(); ++provided_idx)
        expected_to_provided[static_cast<size_t>(
          provided_to_expected[provided_idx])] = static_cast<int>(provided_idx);

      json reordered_args = json::array();
      for (size_t expected_idx = 0; expected_idx < expected_to_provided.size();
           ++expected_idx)
        {
          const int provided_idx = expected_to_provided[expected_idx];
          if (provided_idx < 0)
            throw std::runtime_error(
              "Network argument does not match any expected argument.");
          reordered_args.push_back(args[static_cast<size_t>(provided_idx)]);
        }

      json remapped_inputs = json::array();
      for (const auto &input_idx : inputs)
        {
          const auto provided_idx = input_idx.get<size_t>();
          if (provided_idx >= provided_to_expected.size())
            throw std::runtime_error("Network input index out of range.");
          remapped_inputs.push_back(provided_to_expected[provided_idx]);
        }

      json remapped_outputs = json::array();
      for (const auto &output_idx : outputs)
        {
          const auto provided_idx = output_idx.get<size_t>();
          if (provided_idx >= provided_to_expected.size())
            throw std::runtime_error("Network output index out of range.");
          remapped_outputs.push_back(provided_to_expected[provided_idx]);
        }

      if (remapped_inputs != expected_iface.inputs)
        throw std::runtime_error("Network inputs do not match expected order.");
      if (remapped_outputs != expected_iface.outputs)
        throw std::runtime_error(
          "Network outputs do not match expected order.");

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

    // Before #84 an implicit function result occupied output -1 and had
    // no argument slot. Translate only that representation. The ordinary
    // comparison below still detects changed types, order and directions.
    if (obj->node_type() == NodeType::function && j.contains("output_type"))
      {
        if (j.at("output_type") != reg.at("arguments").at(0).at("type"))
          throw std::runtime_error("Incompatible legacy result type.");
        auto migrated = j;
        migrated.erase("output_type");
        if (migrated.contains("arguments"))
          {
            auto &args = migrated.at("arguments");
            args.insert(args.begin(), reg.at("arguments").at(0));
          }
        for (const auto side : {"inputs", "outputs"})
          if (migrated.contains(side))
            for (auto &index : migrated.at(side))
              index = index.get<int>() + 1;
        return from_json(migrated, obj);
      }

    // If the input JSON contains fields that also exist in the registry
    // description, they must match exactly (except for "value" and
    // "qualified_id", which are allowed to differ when provided).
    for (const auto &[key, val] : j.items())
      {
        if (key == "value" || key == "qualified_id")
          continue;
        if (is_network &&
            (key == "arguments" || key == "inputs" || key == "outputs"))
          continue;
        if (reg.contains(key) && reg.at(key) != val)
          throw std::runtime_error(
            "The json object field '" + key +
            "' does not match the registered value: expected " +
            reg.at(key).dump() + ", got " + val.dump());
      }

    const auto node_type = reg.value("node_type", "");

    if ((node_type == "elementary_constructor" ||
         node_type == "empty_constructor") &&
        !is_network)
      (*obj)();
    if (j.contains("value"))
      {
        const auto &value = j.at("value");
        if (value.is_string())
          obj->parse_string(value.get<std::string>());
        else if (is_network)
          {
            slog_debug("Parsing network node value as nested JSON object");
            obj->parse_string(value.dump());
          }
        else
          throw std::runtime_error(
            "Non-network node 'value' must be a string.");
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
