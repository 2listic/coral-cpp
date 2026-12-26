#include <gtest/gtest.h>

#include "coral_network.h"

namespace
{
  using namespace coral;

  struct Base
  {
    int value;
  };

  struct Result : Base
  {
    explicit Result(int n)
      : Base{n}
    {}

    Result(const Result &) = delete;
    Result(Result &&)      = delete;
  };

  struct Producer
  {
    Result
    read() const
    {
      return Result(n);
    }

    Result
    advance()
    {
      return Result(++n);
    }

    int n = 20;
  };

  TEST(ResultPorts, FactoryReturnsImmobileDerivedValue)
  {
    NodeObject::register_elementary_type<int>();
    const std::function<Result(int)> factory = [](int n) { return Result(n); };
    coral::register_function("make_result", factory).input("n");
    coral::register_constructor<Base>();
    NodeObject::register_base<Result, Base>();
    auto consume = [](const Base &b) { return b.value * 2; };
    coral::register_function("read_base", consume).input("object");
    auto producer = make_node("make_result");
    auto slot     = producer->get_output(0);
    ASSERT_NE(slot, producer);
    EXPECT_FALSE(slot->ready());
    EXPECT_TRUE(slot->is_compatible_with(detail::hash<Base>()));
    EXPECT_FALSE(producer->get_info().contains("output_type"));
    EXPECT_EQ(producer->get_info()["arguments"][0]["name"], "result");

    const auto &port = producer->descriptor().outputs.at(0);
    EXPECT_EQ(port.id, "result");
    EXPECT_EQ(port.type, detail::hash<Result>());
    EXPECT_EQ(port.bases, std::vector<std::string>{detail::hash<Base>()});
    const auto entry = NodeObject::get_registry().at(producer->hash());
    EXPECT_EQ(entry.at("arguments").at(0).at("bases"), port.bases);
    EXPECT_EQ(entry.at("arguments").at(1).at("min_connections"), 1);
    EXPECT_NO_THROW(entry.get<NodeObjectPtr>());

    Network graph;
    auto    input  = graph.add_node(make_node(21));
    auto    source = graph.add_node(producer);
    auto    sink   = graph.add_node(make_node("read_base"));
    graph.add_connection(source, sink, 0, 0);
    graph.add_connection(input, source, 0, 0);
    graph.validate();
    graph.run();
    EXPECT_EQ(producer->get_output(0), slot);
    EXPECT_EQ(slot->get_shared<Base>()->value, 21);
    EXPECT_EQ(producer->get_output(0)->get<Result>().value, 21);
    EXPECT_EQ(graph.get_node(sink)->get_output(0)->get<int>(), 42);
  }

  TEST(ResultPorts, MethodReceiverAndResultAreIndependent)
  {
    coral::register_constructor<Producer>();
    coral::register_method("read_result", &Producer::read).receiver("owner");
    coral::register_method("advance_result", &Producer::advance)
      .receiver("owner");
    auto owner   = make_node(Producer{});
    auto read    = make_node("read_result");
    auto advance = make_node("advance_result");
    ASSERT_EQ(read->n_inputs(), 1u);
    ASSERT_EQ(read->n_outputs(), 1u);
    ASSERT_EQ(advance->n_inputs(), 1u);
    ASSERT_EQ(advance->n_outputs(), 2u);
    read->bind_input(0, owner);
    advance->bind_input(0, owner);
    (*read)();
    (*advance)();
    EXPECT_EQ(read->get_output(0)->get<Result>().value, 20);
    EXPECT_EQ(advance->get_output(0), owner);
    EXPECT_EQ(advance->get_output(1)->get<Result>().value, 21);
    (*advance)();
    EXPECT_EQ(advance->get_output(1)->get<Result>().value, 22);
  }

  TEST(ResultPorts, SharedMethodChecksHandle)
  {
    using Handle = std::shared_ptr<Producer>;
    detail::set_type_alias<Handle>("ResultProducerHandle");
    coral::register_constructor<Handle>();
    coral::register_shared_method("shared_advance", &Producer::advance)
      .receiver("owner");
    auto method = make_node("shared_advance");
    auto handle = make_node<Handle>();
    (*handle)();
    method->bind_input(0, handle);
    EXPECT_THROW((*method)(), std::runtime_error);
    handle->get<Handle>() = std::make_shared<Producer>();
    (*method)();
    EXPECT_EQ(method->get_output(1)->get<Result>().value, 21);
  }

  TEST(ResultPorts, RejectRetiredFunctionEncoding)
  {
    NodeObject::register_elementary_type<int>();
    const std::function<int(int &)> f = [](int &x) { return 2 * ++x; };
    coral::register_function("increment_and_double", f).input("counter");
    auto old    = json::parse(R"({
      "node_type":"function", "inputs":[0], "outputs":[0,-1],
      "arguments":[{"name":"counter","type":"int","connection_type":"pass_through"}],
      "output_type":"int"
    })");
    old["type"] = make_node("increment_and_double")->hash();
    EXPECT_THROW(old.get<NodeObjectPtr>(), std::runtime_error);
    auto current = make_node(old.at("type").get<std::string>())->get_info();
    current["outputs"] = {1, -1};
    EXPECT_THROW(current.get<NodeObjectPtr>(), std::runtime_error);
    EXPECT_THROW(
      json({{"type", "int"}, {"base", "double"}}).get<NodeObjectPtr>(),
      std::runtime_error);
  }

  TEST(ResultPorts, IndependentNamesAndBindings)
  {
    NodeObject::register_elementary_type<int>();
    const std::function<int(int &)> change = [](int &x) { return ++x; };
    coral::register_function("count", change)
      .display_name("Advance")
      .input("counter", "Count")
      .output("total", "Count");
    auto        node  = make_node("count");
    const auto &ports = node->descriptor();
    ASSERT_EQ(ports.outputs.size(), 2u);
    EXPECT_EQ(ports.outputs[1].id, "counter");
    EXPECT_EQ(ports.outputs[1].passthrough_input, 0u);
    EXPECT_EQ(ports.outputs[0].id, "total");
    EXPECT_EQ(ports.outputs[0].name, "Count");
    EXPECT_EQ(ports.inputs[0].name, "Count");
    EXPECT_FALSE(ports.outputs[0].passthrough_input);
    EXPECT_EQ(ports.inputs[0].argument, ports.outputs[1].argument);
    EXPECT_NE(ports.outputs[1].argument, ports.outputs[0].argument);
  }
} // namespace

TEST(ResultPorts, TypeOnlyNodesFailBeforeScheduling)
{
  using namespace coral;
  NodeObject::register_output_type<Result>();
  NodeObject::register_abstract_type<Base>();
  int calls = 0;
  coral::register_function("watch_calls", [&calls]() { ++calls; });
  for (auto node : {make_node<Result>(), make_node<Base>()})
    {
      Network graph;
      graph.add_node(make_node("watch_calls"));
      graph.add_node(node);
      EXPECT_THROW(graph.validate(), std::runtime_error);
      EXPECT_THROW(graph.run(), std::runtime_error);
      EXPECT_EQ(calls, 0);
    }
}

TEST(ResultPorts, ExplicitSelfIsAnOrdinaryPort)
{
  using namespace coral;
  NodeObject::register_elementary_type<int>();
  coral::register_function("custom_result", [](int n) { return n + 1; })
    .input("n")
    .output("self");
  auto        operation = make_node("custom_result");
  const auto &output    = operation->descriptor().outputs.at(0);
  EXPECT_EQ(output.id, "self");
  EXPECT_FALSE(output.passthrough_input);
  operation->set_arguments({make_node(41)});
  (*operation)();
  EXPECT_NE(operation, operation->get_output(0));
  EXPECT_EQ(operation->get_output(0)->get<int>(), 42);
}
