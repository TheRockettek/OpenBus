#pragma once

// Keep frequently repeated implementation details in their caller's timing.
// Detailed tracing builds deliberately retain compiler instrumentation here.
#if defined(OPENBUS_TRACE_PRUNE_LEAVES)
#define OPENBUS_TRACE_LEAF __attribute__((no_instrument_function))
#else
#define OPENBUS_TRACE_LEAF
#endif
