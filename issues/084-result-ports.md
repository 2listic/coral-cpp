# Issues #74 and #84 — Results and network ports

Branch `87-v1-core`

## Description

A returned object must supply its own conversions, including through a
network boundary. Keep the public names of existing ports and separate
native argument positions from the order of the public interface.

## Implementation plan

- [x] Exercise the installed SDK and the Coral v1 service (#87).
- [x] Give each returned value an output-only slot, including methods.
- [x] Derive named ports and native bindings together.
- [x] Preserve the identity of pass-throughs across network boundaries.
- [x] Check the core, deal.II plugin and delegated execution.

## Implementation log

On the original core, a factory returning a derived class failed to feed a
base consumer. A nested mutation failed when the network tried to rebind an
alias. A factory with a mutable argument exposed outputs in a different
order from the values supplied at execution.

The executor now constructs the returned value directly, including for
immobile results. The native argument table remains the serialization
format. Directional port descriptors drive binding and validation.
Network execution binds open child inputs and forwards their actual
outputs. Loading an old interface checks the saved ordinals against the
resolved types. A repeated provider fails during graph validation.
Execution checks open inputs before launching any task.

## Verification

- The core and deal.II tests cover const and mutable receivers, aliases,
  base conversions, nested workflows, legacy output indices, duplicate
  inputs, disconnected values and failure before execution.
- The [SDK test](https://github.com/2listic/coral/blob/main/backends/conformance/coral-cpp/ports.cjs) runs in Coral against coral-cpp `main`
  with two loadable modules. The consumer
  checks the numerical result in C++.
- The [MCP test](https://github.com/2listic/coral/blob/main/backends/conformance/coral-cpp/mcp.cjs) uses the companion service
  changes. It exercises discovery, named edges, a connected literal with
  a fallback, submission and terminal state over stdio.

See the [migration and testing instructions](../doc/ports.md).

## Declarative registration

Functions, constructors and members share one declaration API. A method
names its receiver before the ordinary inputs. Every overload keeps a
concrete ID and can declare a display group and a variant. The external
plugin exercises a free function and a constructed receiver through MCP.
The CLI validates the workflow before invoking tasks. Shared writers
still need explicit ordering through graph edges.
