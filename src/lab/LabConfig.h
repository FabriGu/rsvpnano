#pragma once

// The Lab (sensor toys and tools behind the "Lab" menu row) is compiled for the
// bar board only. Every reference to it from shared code sits under
// `#if RSVP_LAB_ENABLED`, the same pattern as RSVP_USB_TRANSFER_ENABLED.
#ifndef RSVP_LAB_ENABLED
#define RSVP_LAB_ENABLED 0
#endif
