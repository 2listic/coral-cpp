# Plugin ports and Coral v1

The [external plugin](../tools/contract/plugin.cc) multiplies two integers,
then doubles the product in two ways. A function and a method each
pass their result to a consumer accepting a base class. The result has no default, copy or move constructor. The consumer
throws unless it sees 42. This small example checks invocation, inheritance,
discovery and execution without depending on a numerical solver.

## Register the scientific operation once

Suppose an application exports `int scale(int value, int factor)`.
Include `coral.h` and register the operation inside `coral_load_plugin`.
Register the parameter types first. The same declaration supplies the
native executor, the editor and the MCP discovery tools.

```cpp
coral::NodeObject::register_elementary_type<int>();
coral::register_function("math.scale", &scale)
  .display_name("Scale a value")
  .description("Multiply a scalar by a constant factor")
  .input("value", "Value to scale")
  .input("factor", "Multiplication factor")
  .output("result", "Scaled value")
  .category("Mathematics");
```

The stable registry key is `math.scale`. The C++ signature determines
the port types, direction and order. The first string passed to
`.input()` or `.output()` is the stable port ID. An optional second
string sets its `name`, which defaults to the ID. The editor uses the
category as its `palette_section`. A search client can find the function
by its description. A selection of the public discovery fields follows.

```json
{
  "math.scale": {
    "node_type": "function",
    "display_name": "Scale a value",
    "description": "Multiply a scalar by a constant factor",
    "palette_section": "Mathematics",
    "inputs": {
      "value": {"name": "Value to scale", "type": "int", "min_connections": 1},
      "factor": {"name": "Multiplication factor", "type": "int", "min_connections": 1}
    },
    "outputs": {
      "result": {"name": "Scaled value", "type": "int"}
    }
  }
}
```

Save an instance as `{"kind":"registered","type":"math.scale"}`.
Connect to its port by ID. The editor and MCP generate the offline
signature from discovery. The service checks used IDs and compatible
types against the live registry before running.

### What the declaration checks

Call `.input()` once per parameter, in C++ order. A non-void function
already has a return port named `result`. Use `.output()` once to change
its ID or label. A mutable reference automatically exposes the same
argument on both sides. A `void` function may mutate its arguments and
has no return port to name. For example, the rest of the plugin declares
a factory returning an immobile object and a `void` consumer.

```cpp
coral::register_function("twice", &contract::twice)
  .overload("Measure", "Double")
  .description("Double the input")
  .input("input")
  .output("result", "Doubled measurement");
coral::NodeObject::register_base<contract::Result, contract::Measurement>();
coral::register_function("check", &contract::check).input("value");
```

A declaration creates the typed argument table and executor immediately.
The chain fills in the port IDs and metadata directly on that entry.
There is no final commit call and no destructor that can throw. Finish
declarations during single-threaded initialization before using the registry.
A missing input leaves an unnamed argument, which blocks both discovery
and node construction. The same descriptor check enforces unique IDs
within each direction, including pass-through outputs.

An empty ID, a repeated input ID, an extra input, an invalid return
declaration or an empty category raises `std::invalid_argument`.
A rejected setter removes its operation so a corrected declaration can
reuse the ID. A failed constructor leaves the type available to other
operations along with its inheritance relationships. A duplicate
function or method ID leaves the original intact. The prefix `__` is
reserved for registry metadata.

### Construct an object and call a method

The example's `contract::Multiplier` stores a factor and has a
`Result apply(int) const` member. Register its constructor before any
operation that mentions this type. Its stable key is also the type ID
of the constructed value. Omitting the key uses the canonical C++ name.

```cpp
coral::register_constructor<contract::Multiplier, int>("math.Multiplier")
  .input("factor", "Fixed factor")
  .output("multiplier", "Configured multiplier")
  .category("Mathematics");

coral::register_method("math.apply", &contract::Multiplier::apply)
  .receiver("multiplier", "Configured multiplier")
  .input("input", "Value to multiply")
  .output("measurement", "Scaled measurement")
  .category("Mathematics")
  .overload("Measure", "Configured factor");
```

Connect `math.Multiplier.multiplier` to the receiver of `math.apply`.
The receiver is read-only here. A non-const method also forwards the
receiver under the same ID. A method that modifies the object and
returns a value exposes both ports. A void method only forwards its
mutable inputs. A large object such as a triangulation follows these
same rules. No special port name or size flag is needed.

### Protect shared state during execution

Suppose a library keeps its current configuration section in a global
variable. Two constructors can corrupt that state even if each reads a
different file. A function that loads the configuration uses the same
state. Give all three operations the same resource name.

```cpp
coral::register_constructor<DomainSettings, const std::string &>("settings.domain")
  .input("section")
  .mutex("settings.registry");

coral::register_constructor<MeshSettings, const std::string &>("settings.mesh")
  .input("section")
  .mutex("settings.registry");

coral::register_function("settings.read", &read_settings)
  .input("domain")
  .input("mesh")
  .input("file")
  .mutex("settings.registry");
```

Here `read_settings` takes the two settings objects and a file name. Wire
the constructor results to the reader to ensure both exist before parsing.
The mutex prevents overlap. Graph edges specify the required order.

- Declare at most one nonempty name per operation. Constructors, functions,
  methods and shared methods use the same API. Choose a stable, qualified
  name for the shared state and reuse it across plugins.
- Registration resolves the name once in the shared `coral_core`. Every
  instance holds a reference to the same recursive mutex. The lock spans
  the executor call, including result assignment, and unwinds on exceptions.
  Distinct names and unguarded nodes can run concurrently.
- Recursion works on the calling thread. Waiting for another worker that
  needs the same lock can deadlock. Keep the protected work synchronous.
  The lock does not extend to later object destruction, background tasks,
  or external calls that bypass Coral.
- Plugins must use one shared core. Separate static copies, processes and
  MPI ranks have independent locks. Use the application's own coordination
  for cross-process file access and MPI collective ordering.

The name is private to the registration. Workflows cannot choose locks.
The registry, offline signatures and MCP tools stay unchanged. Rebuild the
executable and plugins together when upgrading the core.

### Generate declarations from source

1. Select the public entry points used by the application. Assign one
   stable ID to each concrete signature, including each specialization.
   Register literals, constructors and base relationships before consumers.
   Use one constructor per type. Expose additional construction paths
   through named factory functions that return the same type.
2. Pass a function pointer, typed lambda or `std::function`. Resolve an
   overloaded symbol explicitly, for example with
   `static_cast<int (*)(int, int)>(&scale)`. Keep parameter names in source
   order. For members call `.receiver()` before the first `.input()`.
3. Supply a short description of the operation and labels that explain
   units or constraints. Use `.overload(group, variant)` for a family.
   The two examples above group `twice` and `math.apply` under **Measure**.
   Each retains its own signature. Connect by the chosen registry key.
4. Inspect the live discovery record. Compare port IDs, types, ownership
   and directions with the source. Save a small workflow, validate it
   and compare its output with the original application.

A generator can fill a declaration in a loop. Bind the initial return
value directly to a local variable. Chained setters return a reference.
Use `.metadata(fields)` with a `coral::RegistryMetadata` aggregate to
share documentation or supply a logical class and method for a wrapper.

```cpp
auto declaration = coral::register_function("math.scale", &scale);
for (const auto *id : {"value", "factor"})
  declaration.input(id);
declaration.output("result", "Scaled value").category("Mathematics");
```

Use either this declaration or the first example for `math.scale`.
The registry owns the executor after the declaration goes out of scope.

### Forward a mesh without copying it

The [deal.II plugin](../backends/dealii/include/register_types.h) registers
the grid generator for each supported pair of dimensions. For a 2D mesh
in 2D the declaration reduces to the following code, after registration
of the triangulation and string types.

```cpp
coral::register_function(
  "GridGenerator::generate_from_name_and_arguments<2>",
  &dealii::GridGenerator::generate_from_name_and_arguments<2, 2>)
  .input("triangulation")
  .input("grid_generator_function_name")
  .input("grid_generator_function_arguments");
```

Connect the triangulation constructor's `result` to `triangulation`.
The generator takes the mesh by mutable reference and returns `void`.
The SDK describes the forwarded mesh as an output with
`passthrough_input: "triangulation"`. Wire that output to the next
operation to order the mutation before the read. The mesh remains in
the process that owns it. MCP sees its type and the connection, without
serializing mesh data or requiring a special node class for large objects.

## What the arguments mean

| Declaration | Incoming value | Outgoing value | Ownership |
| --- | --- | --- | --- |
| Object constructor | Constructor parameters | `result` | The constructed node owns the object |
| Parameter by value or `const T &` | One provider | None | Read during invocation |
| Parameter `T &` | One provider | The same object | Mutations are visible through aliases |
| Function returning `T` | Function parameters | One result plus any mutable parameters | The result slot owns the returned object |
| Non-const method returning `T` | Receiver and parameters | Receiver, result and any mutable parameters | Receiver and result have separate storage |
| Const method returning `T` | Receiver and parameters | Result and any mutable parameters | Receiver is read-only |
| Void operation | Receiver if applicable and parameters | Only mutable references | No result slot |

For a shared receiver, register the handle type and use
`register_shared_method`. A null handle fails before invocation. Keep
the registered names of a handle and its pointee distinct. A callable
returning a raw reference needs a wrapper with explicit ownership.
Use a mutable argument when the intended result is an alias.

Use `.output("mesh")` to name a returned or constructed object.
The name `self` is legal when declared explicitly and has no built-in
semantics. Each ID must be unique within its direction. Display labels
may repeat.

## From native registration to an edge

1. The native argument table describes storage. A function result uses
   slot zero. A method result uses slot one after its receiver. These
   slots are removed from the parameter list before calling C++.
2. `NodeObject::descriptor()` exposes ordered `inputs` and `outputs`.
   A port records its ID, label, type, native argument index and output
   bases. An alias records the corresponding input ordinal in
   `passthrough_input`. The descriptor belongs to the node. Re-read it
   after replacing a dynamic interface.
3. Native edges use zero-based ordinals within each direction. Results
   and mutable parameters appear in native argument order. Look up the
   ordinal through the descriptor. A constructor's result refers to the
   constructed node. The owner of a returned value is a separate slot.
4. The service publishes maps keyed by ID. It projects the native
   pass-through ordinal to an input ID and exposes configuration fields
   such as a primitive's `value` separately. The saved workflow uses
   named ports. Its JSON object order has no invocation semantics.
5. Validation follows the concrete producer through mutable references.
   If a factory returns `Derived` and a mutator accepts `Base &`, a
   downstream consumer can still request `Derived`. Declare every
   inheritance relationship with `register_base`.

`get_output(i)` returns a node for a value. Before execution a result
slot can exist while `ready()` is false. Invoking a function constructs
a new value in that slot, including immobile prvalues. A consumer bound
to the slot sees the next result. A previously acquired shared pointer
keeps the previous value alive. Prefer `bind_input` and `get_output`
over assembling the argument vector manually.

## Composing native networks

The native interface exposes unconnected ports in ascending child ID,
then local port ordinal, independently for inputs and outputs. A port key
such as `["4","temperature"]` identifies the child endpoint. Renaming a child
does not change that key. Renumbering children can change it. An exposed
mutable argument uses one storage slot referenced from both directions.
A connected mutable input with a free output publishes the resolved
source type.

`Network::validate()` accepts an open interface for composition. It
rejects cycles, incompatible edges, duplicate edges and two providers for
one input. A duplicate connection ID fails at insertion. `run()` also
requires every open input to have a ready compatible value before any
task starts. A parent binds these values directly and retrieves the child
outputs after completion. Unused outputs are allowed. Removing an edge
clears the previous provider. Order multiple mutations of the same
object explicitly through pass-through edges. The scheduler does not
infer a dependency between independent writers.

A serialized native network includes each nested workflow and its
interface. Loading checks the directional ordinals, argument sharing,
types and endpoint IDs. A permutation of the argument table is valid
when its directional indices still refer to the correct endpoints.
The service resolves transparent editor groups separately.

## Check a graph before running it

```sh
coral-cpp -p /path/to/plugin.so register --registry-path node_types.json
coral-cpp -p /path/to/plugin.so validate graph.json
coral-cpp -p /path/to/plugin.so run graph.json
```

The `validate` command loads the plugin, deserializes literal values,
checks topology and types, and requires a provider for every open input.
It does not run the graph, construct the mesh or write run markers.
Plugin initialization can still acquire resources. A successful check
cannot predict a numerical failure during execution.

## Updating a pre-release plugin

Rebuild the plugin against the installed SDK. Assign stable operation IDs
and replace positional vectors with `.receiver()`, `.input()` and `.output()`.
Replace `NodeObject::register_type<T, Args...>()` with
`coral::register_constructor<T, Args...>()`. Functions and methods use
the free registration functions above. There is no positional overload.
Use `make_node("twice")` for operations and `make_string("mesh.vtk")`
for string values. Bind only the inputs. Read results with `get_output`.

Regenerate native graphs from the new descriptors. Every output refers to
a real argument with an explicit ID. Negative indices, inferred returns,
old compiler-dependent operation keys and placeholder result objects have
no translation path. Regenerate saved workflow signatures in Coral after
rebuilding connections. A label change alone requires no graph edits.

## Test the installed SDK

Use Coral's `main` branch for both the service and its conformance suite,
as in [CI](../.github/workflows/tests.yml). Use Node 22 and a Python
environment containing the service requirements. The following
commands start in the coral-cpp source directory. Use an absolute
`CORAL_SOURCE` pointing at the platform checkout.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
CORAL_KEEP_LONG_TESTS=1 ctest --test-dir build --output-on-failure
cmake --install build --prefix "$PWD/sdk"
cmake -S tools/contract -B build-contract -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH="$PWD/sdk"
cmake --build build-contract
export PYTHON="$(command -v python3)"
"$PYTHON" -m pip install -r "$CORAL_SOURCE/backend/requirements.txt"
npm ci --ignore-scripts --prefix "$CORAL_SOURCE"
export CORAL_CPP_BINARY="$PWD/sdk/bin/Debug/coral-cpp"
export CORAL_DEALII_PLUGIN="$PWD/sdk/lib/Debug/libcoral_backend_dealii.so"
export CORAL_CONTRACT_PLUGIN="$PWD/build-contract/libcontract.so"
node --test --test-name-pattern='^dealii /|PORTS-' tools/contract/ports.cjs
```

The test uses the real orchestrator, a disposable local profile and
the public schema validators. It discovers the installed plugins, checks
the returned type, submits a workflow, reconnects to its status and tries
missing and incompatible providers. A missing plugin fails the test.

## Test discovery and execution through MCP

Use the same Coral checkout as above, with its MCP
dependencies installed. From the same shell run

```sh
npm run build:mcp --prefix "$CORAL_SOURCE"
node --test tools/contract/mcp.cjs
```

The test creates a temporary profile with a single local executable,
plugin path and plugin ID. The standard Coral server reads the registry
through the orchestrator. There is no separate C++ MCP server or
per-operation tool registration.

1. `describe_node` returns the delegated stage's `child_scope`.
   `search_nodes` lists operations in that scope. Abstract types and
   output-only types remain available for type checking.
2. `add_workflow_node` inserts the stage. Its instance ID supplies the
   editing `path`. Use the type scope for discovery and the instance
   path for editing.
3. `connect_workflow_ports` links the literal 7 to an input with local
   fallback 11. The connected value enters `math.scale` with factor 3.
   The product feeds both `twice` and `math.apply`. The latter reads
   a multiplier constructed with factor 2. Each path ends at its own
   `check` node.
4. `validate_workflow`, `submit_workflow` and `inspect_workflow_run`
   verify execution. A successful check requires 7 × 3 × 2 = 42.
   Using the fallback would produce 11 × 3 × 2 = 66.

For a new application, first identify its entry point, inputs, outputs
and a small reproducible reference run. Register wrappers around the
actual operations, build the plugin, configure the target and use this
same discovery sequence. Replace the numerical assertion with a comparison
against the reference output, including tolerances where appropriate.
This procedure still requires a C++ adapter and a configured executable.
