# General USB identity

Generalize version 52 identity matching to SDK entries exposing a physical USB device. Preserve serial fallback for unsupported transports and Windows. Generated CCD/guider/wheel lifecycle and properties remain unchanged; capability queries remain SDK-owned and may connect internally.

Audit: driver queue serializes discovery and connection. Current PID restriction unnecessarily invokes DeviceSerial for other models; SDK confirms that may connect. Existing 49 cases cover class behavior and Infinity identity. New coverage must include identical models, event/SDK order mismatch, duplicate events, mixed fallback and physical reconnect. Match event/connect with current bus/address, but use stable USB topology for duplicate-name suffixes when available. Do not query serial descriptors by opening USB handles or rename live devices. A missing topology falls back to bus/address naming. Unsuffixed first-device naming remains the established behavior, hence attachment order still affects which identical model is unsuffixed.

Non-interactive fake-SDK-only testing authorized; hardware deferred by owner to reservation. macOS build available; Linux/Windows runtime unavailable. Existing project registrations suffice; no new properties or source files outside ticket records.
