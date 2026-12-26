#include <gtest/gtest.h>

#include "coral_network.h"

namespace
{
  using namespace coral;

  // Exercise native serialization at every level, including the child edge
  // indices. Transparent groups in public workflows are flattened separately.
  NodeObjectPtr
  wrap(const Network &child)
  {
    return json{{"type", detail::hash<Network>()}, {"value", child.to_json()}}
      .get<NodeObjectPtr>();
  }

  TEST(NetworkPorts, NestedMutableInputAndResult)
  {
    NodeObject::register_elementary_type<int>();
    Network::register_node();
    const std::function<int(int &)> change = [](int &n) { return 2 * ++n; };
    NodeObject::register_function(change, {"change_twice", "counter"});
    Network child;
    child.add_node(make_node("change_twice"));
    Network middle;
    middle.add_node(wrap(child));
    auto node = wrap(middle);
    ASSERT_EQ(node->n_outputs(), 2u);
    EXPECT_EQ(node->descriptor().outputs[1].passthrough_input, 0u);
    EXPECT_EQ(node->descriptor().outputs[0].type, detail::hash<int>());
    for (int n : {20, 41})
      {
        auto input = make_node(n);
        node->bind_input(0, input);
        (*node)();
        EXPECT_EQ(node->get_output(1), input);
        EXPECT_EQ(input->get<int>(), n + 1);
        EXPECT_EQ(node->get_output(0)->get<int>(), 2 * (n + 1));
      }
  }

  struct Parent
  {
    int value = 8;
  };
  struct Child : Parent
  {};

  TEST(NetworkPorts, ConcreteTypeAcrossMutableBase)
  {
    Network::register_node();
    NodeObject::register_type<Child>();
    NodeObject::register_type<Parent>();
    NodeObject::register_base<Child, Parent>();
    const std::function<void(Parent &)> bump = [](Parent &p) { ++p.value; };
    NodeObject::register_function(bump, {"bump_parent", "parent"});
    Network    inner;
    const auto source = inner.add_node(make_node<Child>());
    const auto target = inner.add_node(make_node("bump_parent"));
    inner.add_connection(source, target, 0, 0);
    auto        node = wrap(inner);
    const auto &port = node->descriptor().outputs.at(0);
    EXPECT_EQ(port.type, detail::hash<Child>());
    EXPECT_EQ(port.bases, std::vector<std::string>{detail::hash<Parent>()});
    (*node)();
    EXPECT_EQ(node->get_output(0)->get<Child>().value, 9);
  }

  TEST(NetworkPorts, DuplicateLabelsUseChildEndpoints)
  {
    Network::register_node();
    NodeObject::register_elementary_type<int>();
    const std::function<void(int &)> bump = [](int &n) { ++n; };
    NodeObject::register_function(bump, {"bump_local", "n"});
    Network inner;
    for (int i = 0; i < 2; ++i)
      inner.add_node(make_node("bump_local"));
    auto data     = wrap(inner)->get_info();
    data["value"] = inner.to_json();
    auto &args    = data.at("arguments");
    EXPECT_NE(args[0]["port_id"], args[1]["port_id"]);
    args[0]["name"] = "renamed";
    auto node       = data.get<NodeObjectPtr>();
    auto a          = make_node(10);
    auto b          = make_node(20);
    node->bind_input(0, a);
    node->bind_input(1, b);
    (*node)();
    EXPECT_EQ(node->get_output(0), a);
    EXPECT_EQ(node->get_output(1), b);
    EXPECT_EQ(a->get<int>(), 11);
    EXPECT_EQ(b->get<int>(), 21);
    args[1].erase("port_id");
    EXPECT_THROW(data.get<NodeObjectPtr>(), std::runtime_error);
    args[1]["port_id"] = args[0]["port_id"];
    EXPECT_THROW(data.get<NodeObjectPtr>(), std::runtime_error);
  }
} // namespace

TEST(NetworkPorts, MissingChildValueIsRejected)
{
  coral::Network::register_node();
  const auto data =
    nlohmann::json{{"type", coral::detail::hash<coral::Network>()}};
  EXPECT_THROW(data.get<coral::NodeObjectPtr>(), std::runtime_error);
}

TEST(NetworkPorts, RejectInvalidFeedsBeforeAnyTask)
{
  using namespace coral;
  NodeObject::register_elementary_type<int>();
  static int calls = 0;
  calls            = 0;
  auto touch       = []() { ++calls; };
  auto consume     = [](const int &) {};
  NodeObject::register_function(touch, {"touch_counter"});
  NodeObject::register_function(consume, {"required_input", "n"});
  Network graph;
  graph.add_node(make_node("touch_counter"));
  auto target = graph.add_node(make_node("required_input"));
  auto source = graph.add_node(make_node(42));
  EXPECT_NO_THROW(graph.validate());
  EXPECT_THROW(graph.run(), std::runtime_error);
  EXPECT_EQ(calls, 0);
  graph.add_connection(0, source, target, 0, 0);
  EXPECT_THROW(graph.add_connection(0, source, target, 0, 0),
               std::runtime_error);
  graph.add_connection(1, source, target, 0, 0);
  EXPECT_THROW(graph.run(), std::runtime_error);
  EXPECT_EQ(calls, 0);
  graph.remove_nodes_and_connections({}, {1});
  graph.run();
  EXPECT_EQ(calls, 1);
  graph.remove_nodes_and_connections({}, {0});
  EXPECT_THROW(graph.run(), std::runtime_error);
  EXPECT_EQ(calls, 1);
}

TEST(NetworkPorts, EmptyCollectionsRoundTripAsObjects)
{
  coral::Network network;
  const auto     data = network.to_json();
  EXPECT_TRUE(data.at("workflow").at("nodes").is_object());
  EXPECT_TRUE(data.at("workflow").at("edges").is_object());
  EXPECT_NO_THROW(network.from_json(data));
}
