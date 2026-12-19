# Infinity discovery workaround

Avoid temporary serial connections for USB 20e7:df3f on SDK platforms exposing ArtemisDeviceGetLibUSBDevice; preserve legacy and Windows fallback, generated logical-device sharing, properties and SDK binaries.

Audit: generated SDK hotplug runs on the driver queue; serial lookup scans all indices for discovery, open and removal. This temporarily connects Infinity and exposes the reported SDK race. USB handles from the SDK and INDIGO use separate contexts; compare bus/address. Generator owns USB references and CCD/guider/wheel shared sessions. Existing 47-case fake SDK covers exposures, guider timing, wheel, lifecycle, errors, capacity and reload. Missing coverage: Infinity PID-specific discovery and mixed index ordering. No property changes intended. Build integration already registers the .driver and test source. Windows SDK lacks the USB getter; preserve existing serial behavior.

Owner authorized non-interactive fake-SDK tests only. Physical Infinity and other Atik tests require reservation; no hardware validation claimed. macOS native build available, Linux and Windows execution unavailable here.
