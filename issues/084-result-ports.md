# Issues #74 and #84 — Results and network ports

Branch `87-v1-core`

## Description

A returned object must supply its own conversions, including through a
network boundary. Keep the public names of existing ports and separate
native argument positions from the order of the public interface.

## Implementation plan

- [ ] Exercise the installed SDK and the Coral v1 service (#87).
- [ ] Give each returned value an output-only slot, including methods.
- [ ] Derive named ports and native bindings together.
- [ ] Preserve the identity of pass-throughs across network boundaries.
- [ ] Check the core, deal.II plugin and delegated execution.

## Implementation log

On the original core, a factory returning a derived class failed to feed a
base consumer. A nested mutation failed when the network tried to rebind an
alias. A factory with a mutable argument exposed outputs in a different
order from the values supplied at execution.
