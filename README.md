# Coral C++

[Coral manual](https://2listic.github.io/coral/manual/components/cpp/) · [Workflow contract v1](https://github.com/2listic/coral/blob/main/schemas/workflow-contract-v1.md) · [Plugin guide](doc/ports.md) · [C++ API](https://2listic.github.io/coral-cpp/)

**Coral C++** runs typed computational graphs and provides an SDK for
exposing C++ libraries as nodes in [Coral](https://github.com/2listic/coral).
For example, one node can construct a deal.II triangulation, a second can
refine it in place and a third can write the mesh to a VTK file. The mesh
stays in memory between calls.

- **Coral Platform** provides the editor and dashboard. The editor and
  Coral's Model Context Protocol (MCP) tools use the same workflow contract.
- A **backend** publishes the available operations and runs workflows.
  Coral's [Python and Node.js orchestrators](https://github.com/2listic/coral/tree/main/backends)
  can delegate a child graph to a configured C++ target.
- **Coral C++** supplies the native runtime, the `coral-cpp` executable
  and the `coral::core` CMake target. A **plugin** supplies the types and
  operations for one installation. You can also use the runtime directly.

For a complete scientific workflow, follow the
[deal.II and ImmersX Poisson tutorial](https://github.com/2listic/coral/tree/main/backends/node/examples/poisson).
To try the SDK without a solver, build the small plugin below.

## Build system (CMake)

Use a C++20 compiler, CMake 3.20 or newer for this example and Ninja.
Install GoogleTest to include the core tests. The recursive checkout
includes EnTT. In an existing checkout run `git submodule update --init --recursive`.

```sh
git clone --recurse-submodules https://github.com/2listic/coral-cpp.git
cd coral-cpp
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCORAL_BUILD_BACKEND_DEALII=OFF
cmake --build build
cmake --install build --prefix "$PWD/build/sdk"
cmake -S tools/contract -B build/contract -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH="$PWD/build/sdk"
cmake --build build/contract
```

The last two commands build an [external plugin](https://github.com/2listic/coral-cpp/blob/main/tools/contract/plugin.cc)
using only the installed headers and CMake package. Use the same compiler,
dependencies, SDK revision and build configuration for the plugin and CLI.

| CMake option | Default | Effect |
| --- | --- | --- |
| `CORAL_BUILD_BACKEND_DEALII` | `ON` | Build the deal.II plugin if CMake finds deal.II 9.5 or newer. |
| `CORAL_BUILD_SHARED_CORE` | `ON` | Share one registry between the host and its plugins. Keep this enabled for plugins. |
| `CORAL_BUILD_TESTS` | `ON` | Build the available GoogleTest suites. |
| `CORAL_INSTALL` | `ON` | Install the CLI, library, headers, CMake package and any built deal.II plugin. |

If you omit the build type with a single-configuration generator, CMake
defaults to Release. With Ninja Multi-Config, build and install each
required configuration separately
using `--config Debug` and `--config Release`. A prefix can contain both
`bin/Debug` and `bin/Release` with corresponding library directories.

<!-- Keep the legacy inbound link from Coral's component reference. -->
<a id="prectical-usage"></a>

## Native CLI

Run the [native graph](doc/examples/native.json) from the repository root.
The example uses the module filename produced by Ninja on Linux and macOS.

```sh
cli="$PWD/build/sdk/bin/Debug/coral-cpp"
plugin="$PWD/build/contract/libcontract.so"
graph="$PWD/doc/examples/native.json"
mkdir -p build/run
"$cli" -p "$plugin" register --registry-path build/run/node_types.json
"$cli" -p "$plugin" validate "$graph"
"$cli" -p "$plugin" run "$graph" --graph build/run/network.dot --touch-dir build/run
```

1. **Register** loads the plugin and writes the native registry. Look up
   `twice` and inspect the `port_id` fields of its arguments.
2. **Validate** checks that the graph has compatible connections and a
   provider for every input. Loading a plugin can initialize resources.
   Validation skips the computational tasks.
3. **Run** sends the integer 21 to `twice`. Its `result` feeds `check`,
   which throws unless the measurement is 42. Expect a zero exit status
   and a `build/run/verify.succeeded` marker. Change 21 to 20 in a
   copy and validation still succeeds, but execution fails.

Use `-p` or `--plugin` before the subcommand. An optional JSON file after
`register` can supply the same top-level `plugin` settings as a native
graph. The default registry path is `node_types.json`. Use `run --help`
for options including `--register`, `--graph` and `--touch-dir`.

## Run through Coral Platform

Use the same CLI and plugin with either the
[Python](https://github.com/2listic/coral/tree/main/backends/python) or
[Node.js](https://github.com/2listic/coral/tree/main/backends/node)
orchestrator. Follow the [local setup guide](https://github.com/2listic/coral/blob/main/docs/run-coral-local.md)
to create a local host with writable working and run directories.

1. In **Backend Settings → Programs**, add a **V1 compatible backend**
   named `Sample`. Choose the local execution environment and CLI transport.
   Set the executable to the path in `$cli` and add `CORAL_PLUGIN` to the
   program environment with the path in `$plugin`. Check and save the profile.
2. Choose **File → Import Graph** and open
   [doc/examples/workflow-v1.json](doc/examples/workflow-v1.json).
   Open the `orchestrator::Sample` stage. Its child canvas contains an
   integer with value 21, `twice` and `check`. Follow `int.result` to
   `twice.input`, then `twice.result` to `check.value`.
3. Return to the root, validate and run. The stage and all three children
   should succeed. The saved workflow contains the public port signatures.
   The profile supplies the machine-specific paths.

To check discovery independently, run
`echo '{"version":1,"operation":"describe"}' | CORAL_PLUGIN="$plugin" "$cli" exchange`.
Each invocation reads one JSON request from stdin and writes one reply to
stdout. The runtime validates and submits flat graphs of registered nodes
with named ports. Submission runs synchronously. A later `status` request
can read the terminal state from `$XDG_STATE_HOME/coral-cpp/runs` or
`~/.local/state/coral-cpp/runs`. On non-Apple platforms the CLI build
requires the OpenSSL Crypto development library.

You can also use the workflow backend's CLI. From the Coral C++ checkout,
set `backend` to the absolute path of the selected `bin/coral-backend`
launcher and `profile` to the saved backend configuration file.

```sh
"$backend" --configuration "$profile" validate doc/examples/workflow-v1.json
"$backend" --configuration "$profile" run doc/examples/workflow-v1.json
```

### JSON serialization

Choose the document that matches the program reading it.

| | Coral workflow v1 | Native C++ graph |
| --- | --- | --- |
| Reader | Editor, MCP tools and workflow backend | `coral-cpp` and `coral::Network::from_json()` |
| Registry | `describe` publishes a scoped registry with named ports | `register` writes argument tables and ordered port indices |
| Saved graph | `version: 1`, root `registry`, scoped signatures in `registries` and a `workflow` | `Network::to_json()` writes `workflow.nodes` and `workflow.edges` |
| Connection | Each endpoint specifies a node ID and a port ID | Each edge specifies numeric node IDs and zero-based output and input positions |

Pass a saved v1 workflow to the backend for
[validation and submission](https://github.com/2listic/coral/blob/main/schemas/workflow-contract-v1.md#validate-and-submit).
The adapter translates the delegated graph for the runtime. Pass only
the native graph to `coral-cpp validate` or `coral-cpp run`.
The [plugin guide](doc/ports.md) traces one edge through both formats.
See the [saved workflow rules](https://github.com/2listic/coral/blob/main/schemas/workflow-contract-v1.md#saved-workflow)
and the [backend integration guide](https://github.com/2listic/coral/blob/main/docs/backend-integration.md)
for the public exchange.

## Backend plugins and registries

A C++ plugin extends the runtime used by a backend. Use the
[external CMake project](https://github.com/2listic/coral-cpp/blob/main/tools/contract/CMakeLists.txt)
as a template for a module that links to the installed package.

```cmake
find_package(coral CONFIG REQUIRED)
add_library(my_plugin MODULE plugin.cc)
target_link_libraries(my_plugin PRIVATE coral::core)
```

Include `coral.h` and `coral_plugin.h`. Export the three functions declared
in [the plugin ABI](https://github.com/2listic/coral-cpp/blob/main/core/include/coral_plugin.h)
with `CORAL_PLUGIN_EXPORT`.

| Function | Responsibility |
| --- | --- |
| `coral_plugin_name()` | Return the plugin name, such as `"contract"`. |
| `coral_load_plugin(subjson, logger)` | Read the JSON settings, register the types and operations and return zero on success. |
| `coral_unload_plugin()` | Release plugin resources after the host clears the registry. |

For logging, include `coral_log.h`, assign `coral_active_logger = logger`
and `coral_active_plugin_name = coral_plugin_name()` during loading, then
call `coral_log_info`, `coral_log_warn` or the other
[logging macros](https://github.com/2listic/coral-cpp/blob/main/core/include/coral_log.h).
The host owns the logger. Avoid linking or initializing slog in the module.

### Type registration system

For a function `int scale(int value, int factor)`, register the literal
type first, then name its inputs in declaration order.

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

The signature determines types and directions. The operation ID
`math.scale` and port IDs such as `factor` persist in workflows. The
optional second string labels the port. Give each overload a distinct
operation ID and use `.overload(group, variant)` to group related choices.

| C++ declaration | Registration | Ports to name |
| --- | --- | --- |
| Function or typed lambda | `coral::register_function(id, fn)` | One `.input()` per parameter |
| Constructor | `coral::register_constructor<T, Args...>(id)` | One `.input()` per parameter |
| Member function | `coral::register_method(id, &T::fn)` | `.receiver()` before parameters |
| Member on a shared handle | `coral::register_shared_method(id, &T::fn)` | `.receiver()` for the handle before parameters |

Constructors, literals and return values default to an output named
`result`. Use `.output()` to customize a constructor or return port.
A mutable reference automatically forwards the same object. See
[plugin ports and ownership](doc/ports.md) for examples with methods,
base classes, generated registrations and shared resources.

### Build the deal.II plugin

With deal.II installed, configure a separate build. Set `DEAL_II_DIR`
if CMake needs help locating the installation.

```sh
cmake -S . -B build-dealii -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build-dealii --target coral coral_backend_dealii
build-dealii/core/coral-cpp -p build-dealii/backends/dealii/libcoral_backend_dealii.so \
  register --registry-path build-dealii/node_types.json
```

The build target `coral` produces the executable `coral-cpp`.
The [deal.II plugin](https://github.com/2listic/coral-cpp/blob/main/backends/dealii/src/plugin_dealii.cc)
calls `coral::register_all_types()` to register the
[available operations](https://github.com/2listic/coral-cpp/blob/main/backends/dealii/include/register_types.h).

## Core architecture

A `coral::NodeObject` represents a value, a callable or a nested network.
Its descriptor lists the inputs and outputs in native edge order.
A `coral::Network` records nodes and connections and exposes unconnected
ports for composition.

### Example usage

This standalone program uses the same SDK as a plugin. Link the
executable to `coral::core` and run it in a writable directory.

```cpp
#include <coral.h>
#include <coral_network.h>
#include <iostream>

int main()
{
  coral::NodeObject::register_elementary_type<int>();
  coral::register_function("double_int", [](int x) { return 2 * x; })
    .input("value");

  coral::Network network;
  const auto source = network.add_node(coral::make_node(21));
  const auto twice = network.add_node(coral::make_node("double_int"));
  network.add_connection(source, twice, 0, 0);
  network.run();
  std::cout << network.get_node(twice)->get_output(0)->get<int>() << '\n';
}
```

### Execution model

`Network::validate()` checks topology and types across the complete graph.
Open inputs are allowed for composition. `run()` requires a ready value
for each open input before scheduling tasks. Taskflow can run independent
nodes concurrently, including sinks that produce no output. Use edges
to order mutations. Use `.mutex("library.resource")` to prevent concurrent
calls into shared library state within a process.

With `plugin.MPI.enabled` set to true in the native input, the CLI uses
one Taskflow worker per rank. The deal.II plugin initializes MPI in this
mode. The backend or external launcher starts the ranks.

### API reference (user-facing)

| Task | Entry points |
| --- | --- |
| Create nodes | `coral::make_node(value)`, `coral::make_node(operation_id)`, `coral::make_string(text)` for literal strings |
| Describe a node | `descriptor()`, `get_info()`, `NodeObject::get_registry()` |
| Register inheritance | `NodeObject::register_abstract_type<T>()`, `NodeObject::register_base<Derived, Base>()` |
| Bind inputs directly | `coral::connect`, `bind_input()`, `bind_inputs()` check types as each input is bound |
| Read results | `get_output(i)`, `ready()`, `get<T>()`, `get_shared<T>()` |
| Compose networks | `Network::register_node()`, `get_inputs()`, `get_outputs()`, `add_node()`, `add_connection()` |
| Save or inspect a network | `to_json()`, `from_json()`, `output_dot()` |

See the [generated API reference](https://2listic.github.io/coral-cpp/)
for signatures and the [plugin guide](doc/ports.md) for the lifetime of
results and pass-through objects.

## Tests

With GoogleTest installed, run the core and external plugin checks after
the first build.

```sh
ctest --test-dir build --output-on-failure --no-tests=error
ctest --test-dir build/contract --output-on-failure --no-tests=error
```

For the optional deal.II build, run both suites from the repository root.

```sh
cmake --build build-dealii --target run_dealii_backend_tests run_dealii_plugin_tests
```

See [deal.II test output](backends/dealii/tests/TEST_OUTPUT_USAGE.md) and
[contributing to Coral C++](CONTRIBUTING.md). Coral maintains the
[workflow and MCP conformance suite](https://github.com/2listic/coral/tree/main/backends/conformance/coral-cpp).

## Container image

The [container workflow](https://github.com/2listic/coral-cpp/blob/main/.github/workflows/docker-publish.yml)
publishes Linux AMD64 and ARM64 images. The default entry point runs
the Release CLI. Mount a writable directory to keep the exported registry.

```sh
mkdir -p build/registry
docker run --rm -v "$PWD/build/registry:/work" ghcr.io/2listic/coral-cpp:main \
  -p /opt/dealiix/coral/Release/lib/Release/libcoral_backend_dealii.so register
```

The image includes matching SDKs and deal.II plugins under
`/opt/dealiix/coral/Release` and `/opt/dealiix/coral/Debug`. For Debug
use `--entrypoint /opt/dealiix/coral/Debug/bin/Debug/coral-cpp` before
the image name and the plugin under `/opt/dealiix/coral/Debug/lib/Debug`.
Stable tags on main promote tested images. The `latest` tag follows
the highest published stable release.

## Author

Luca Heltai <luca.heltai@unipi.it>
