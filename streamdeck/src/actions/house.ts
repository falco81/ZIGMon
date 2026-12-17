import { action } from "@elgato/streamdeck";
import { ZigmonAction } from "./base.js";

// The house's own health (core/house-status.ts): each needs a ZIGMon whose hello says "house-status".

/** Security alerts: the open alerts, coloured by the most serious; a press opens it in ZIGMon, a long press hushes the notifications for 1 h. */
@action({ UUID: "com.zigmon.streamdeck.alerts" })
export class AlertsAction extends ZigmonAction {
  readonly kind = "alerts" as const;
}

/** Power & cost: the house's power now with the last hour; a press shows today's kWh and its cost. */
@action({ UUID: "com.zigmon.streamdeck.energy" })
export class EnergyAction extends ZigmonAction {
  readonly kind = "energy" as const;
}

/** Gateway health: green, orange or red over the ESP32 gateways and their radios; a press shows which and why. */
@action({ UUID: "com.zigmon.streamdeck.gateways" })
export class GatewaysAction extends ZigmonAction {
  readonly kind = "gateways" as const;
}

/** (1.5.0) Zigbee & radio: the gateways' EFR32 radios - interference, jamming, an open network, the Zigbee devices heard; a press shows the quietest channel. */
@action({ UUID: "com.zigmon.streamdeck.radio" })
export class RadioAction extends ZigmonAction {
  readonly kind = "radio" as const;
}
