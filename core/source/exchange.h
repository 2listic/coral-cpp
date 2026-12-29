#pragma once

#if defined(_WIN32)
#  include <io.h>
#else
#  include <unistd.h>
#endif
#include <map>
#include <random>
#include <regex>
#include <set>
#ifdef __APPLE__
#  include <CommonCrypto/CommonDigest.h>
#else
#  include <openssl/sha.h>
#endif

namespace exchange
{
  std::string
  digest(const json &value)
  {
    const auto    text = value.dump();
    unsigned char hash[32];
#ifdef __APPLE__
    CC_SHA256(text.data(), text.size(), hash);
#else
    SHA256(reinterpret_cast<const unsigned char *>(text.data()),
           text.size(),
           hash);
#endif
    std::ostringstream result;
    result << "sha256:" << std::hex << std::setfill('0');
    for (const auto byte : hash)
      result << std::setw(2) << static_cast<unsigned>(byte);
    return result.str();
  }

  json
  describe(const json &native, const std::string &plugin)
  {
    json result = json::object();
    for (const auto &[key, entry] : native.items())
      {
        if (key.starts_with("__"))
          continue;
        auto &node = result[key];
        node       = entry;
        node.erase("type");
        node.erase("arguments");
        for (const std::string side : {"inputs", "outputs"})
          {
            auto &ports = node[side] = json::object();
            for (const auto &n : entry.at(side))
              {
                auto port = entry.at("arguments").at(n.get<size_t>());
                const std::string id = port.at("port_id");
                if (ports.contains(id))
                  throw std::runtime_error("Duplicate port " + id);
                if (port.at("connection_type") == "pass_through")
                  {
                    if (side == "outputs")
                      port["passthrough_input"] = id;
                    else if (!port.contains("min_connections"))
                      port["min_connections"] = 1;
                  }
                port.erase("port_id");
                port.erase("connection_type");
                ports[id] = port;
              }
          }
        if (entry.at("node_type") == "elementary_constructor")
          node["inputs"]["value"] = {{"name", "value"},
                                     {"type", key},
                                     {"configuration_path", {"value"}}};
        if (entry.at("node_type") == "abstract" ||
            entry.at("node_type") == "output_only")
          node["hidden"] = true;
      }
    const auto revision = digest(result);
    result["__backend"] = {{"id", "coral"},
                           {"plugin", plugin},
                           {"version", "1"},
                           {"type_matching", "coral-cpp"},
                           {"operations",
                            {"describe", "validate", "submit", "status"}},
                           {"configuration_digest", ""},
                           {"registry_digest", revision}};
    return result;
  }

  json
  lower(const json &document, const json &registry)
  {
    if (document.at("version") != 1 ||
        !document.value("required_features", json::array()).empty())
      throw std::runtime_error("Expected a supported v1 workflow");
    const auto &signatures =
      document.at("registries").at(document.at("registry").get<std::string>());
    const auto &graph = document.at("workflow");
    json        nodes = json::object(), edges = json::object();
    std::map<std::string, size_t> indices;
    for (const auto &[key, item] : graph.at("nodes").items())
      {
        const auto name = item.value("id", key);
        if (item.at("kind") != "registered" || item.contains("run_when") ||
            item.contains("instance_ports") ||
            !signatures.contains(item.at("type").get<std::string>()) ||
            indices.contains(name))
          throw std::runtime_error("Unsupported or duplicate node " + name);
        const auto index = indices.size();
        indices.emplace(name, index);
        auto &node = nodes[std::to_string(index)];
        node       = json::object();
        for (const auto field : {"type", "value", "configuration", "name"})
          if (item.contains(field))
            node[field] = item.at(field);
        node["qualified_id"] = std::to_string(index);
        const auto &definition =
          registry.at(item.at("type").get<std::string>());
        if (definition.at("node_type") == "elementary_constructor")
          {
            if (item.contains("configuration") &&
                item.at("configuration").contains("value"))
              node["value"] = item.at("configuration").at("value");
            if (node.contains("value") && !node.at("value").is_string())
              node["value"] = node.at("value").dump();
            node.erase("configuration");
          }
      }
    // A public primitive input overrides the saved fallback. Native
    // constructors take that value directly, without an incoming edge.
    std::map<size_t, size_t> providers;
    std::set<std::string>    consumed;
    for (const auto &[key, edge] : graph.at("edges").items())
      {
        const auto &to     = edge.at("target");
        const auto  target = indices.at(to.at("node").get<std::string>());
        const auto  type =
          nodes.at(std::to_string(target)).at("type").get<std::string>();
        if (registry.at(type).at("node_type") != "elementary_constructor")
          continue;
        const auto &from   = edge.at("source");
        const auto  source = indices.at(from.at("node").get<std::string>());
        if (to.at("port") != "value" || from.at("port") != "result" ||
            nodes.at(std::to_string(source)).at("type") != type ||
            !providers.emplace(target, source).second)
          throw std::runtime_error("Invalid primitive input in edge " + key);
        consumed.insert(key);
      }
    for (const auto &[target, provider] : providers)
      {
        auto             source = provider;
        std::set<size_t> seen{target};
        while (providers.contains(source))
          {
            if (!seen.insert(source).second)
              throw std::runtime_error("Cyclic primitive inputs");
            source = providers.at(source);
          }
        nodes.at(std::to_string(target))["value"] =
          nodes.at(std::to_string(source)).at("value");
      }
    for (const auto &[key, edge] : graph.at("edges").items())
      {
        if (consumed.contains(key))
          continue;
        auto &record = edges[std::to_string(edges.size())];
        for (const std::string direction : {"source", "target"})
          {
            const auto &end   = edge.at(direction);
            const auto  index = indices.at(end.at("node").get<std::string>());
            const auto &type  = registry.at(
              nodes.at(std::to_string(index)).at("type").get<std::string>());
            const auto &ports =
              type.at(direction == "source" ? "outputs" : "inputs");
            const auto it =
              std::find_if(ports.begin(), ports.end(), [&](const auto &n) {
                return type.at("arguments")
                         .at(n.template get<size_t>())
                         .at("port_id") == end.at("port");
              });
            if (it == ports.end())
              throw std::runtime_error("Unknown port in edge " + key);
            record[direction] = index;
            record[direction == "source" ? "source_output" : "target_input"] =
              std::distance(ports.begin(), it);
          }
      }
    return {{"workflow", {{"nodes", nodes}, {"edges", edges}}}};
  }

  fs::path
  store()
  {
    if (const auto *base = std::getenv("XDG_STATE_HOME"); base && *base)
      return fs::path(base) / "coral-cpp" / "runs";
    if (const auto *home = std::getenv("HOME"))
      return fs::path(home) / ".local" / "state" / "coral-cpp" / "runs";
    throw std::runtime_error("Set XDG_STATE_HOME");
  }

  json
  dispatch(const json &request, const fs::path &path)
  {
    if (request.at("version") != 1)
      throw std::runtime_error("Expected version 1");
    const auto &operation = request.at("operation");
    if (operation == "status")
      {
        const std::string id = request.at("run_id");
        if (!std::regex_match(id, std::regex("run-[a-f0-9]{32}")))
          throw std::runtime_error("Invalid run ID");
        return json::parse(std::ifstream(store() / id / "state.json"));
      }
    if (path.empty())
      throw std::runtime_error("Select a plugin with CORAL_PLUGIN or -p");
    CoralLogger logger;
    logger.display = &slog_display;
    BackendPlugin plugin(path, json::object(), &logger);
    const json    native   = coral::NodeObject::get_registry();
    const auto    registry = describe(native, plugin.name());
    if (operation == "describe")
      return registry;
    if (operation != "validate" && operation != "submit")
      throw std::runtime_error("Unsupported operation");
    if (request.at("configuration_digest") != "" ||
        request.at("registry_digest") !=
          registry.at("__backend").at("registry_digest"))
      throw std::runtime_error("Refresh the active registry");
    auto           data = lower(request.at("network"), native);
    coral::Network network;
    network.from_json(data);
    if (!network.get_inputs().empty())
      throw std::runtime_error("Missing input provider");
    if (operation == "validate")
      return {{"valid", true}, {"nodes", json::object()}};
    std::random_device random;
    std::ostringstream name;
    name << "run-" << std::hex << std::setfill('0');
    for (unsigned n = 0; n < 16; ++n)
      name << std::setw(2) << (random() & 255);
    const auto folder = store() / name.str();
    if (!fs::create_directories(folder))
      throw std::runtime_error("Run ID already exists");
    coral::Network::set_touch_file_base_path(folder);
    json result = {{"run_id", name.str()},
                   {"revision", 1},
                   {"state", "succeeded"},
                   {"nodes", json::object()}};
    try
      {
        network.run();
        for (const auto &[key, node] :
             request.at("network").at("workflow").at("nodes").items())
          result["nodes"][key] = {{"qualified_id", key},
                                  {"state", "succeeded"},
                                  {"node_path", {node.value("id", key)}}};
      }
    catch (const std::exception &e)
      {
        result["state"] = "failed";
        result["error"] = {{"code", "execution_error"}, {"message", e.what()}};
      }
    std::ofstream output(folder / "state.json");
    if (!(output << result << std::endl))
      throw std::runtime_error("Cannot save run status");
    return result;
  }

  int
  serve(const fs::path &path)
  {
    json response = {{"version", 1}};
    // Route the plugin's C and C++ output to stderr throughout the call.
    std::cout.flush();
    const int channel = dup(fileno(stdout));
    if (channel < 0 || dup2(fileno(stderr), fileno(stdout)) < 0)
      return EXIT_FAILURE;
    try
      {
        const json request    = json::parse(std::cin);
        response["operation"] = request.at("operation");
        response["result"]    = dispatch(request, path);
      }
    catch (const std::exception &e)
      {
        response["error"] = {{"code", "invalid_request"},
                             {"message", e.what()}};
      }
    std::cout.flush();
    fflush(stdout);
    if (dup2(channel, fileno(stdout)) < 0)
      return EXIT_FAILURE;
    close(channel);
    std::cout << response << std::endl;
    return EXIT_SUCCESS;
  }
} // namespace exchange
