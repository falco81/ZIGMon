/**
 * (1.3.6) The SDK side of the Light dial and the Room page keys: one view per dial or key, every event
 * handed to it, and their property inspectors' messages (ui/lightdial.html, ui/roompage.html).
 */
import streamDeck, {
  action, SingletonAction, type DialDownEvent, type DialRotateEvent, type DialUpEvent, type DidReceiveSettingsEvent, type KeyDownEvent, type KeyUpEvent,
  type PropertyInspectorDidAppearEvent, type SendToPluginEvent, type TouchTapEvent, type WillAppearEvent,
  type WillDisappearEvent,
} from "@elgato/streamdeck";
import type { JsonObject, JsonValue } from "@elgato/utils";
import type { FeedbackPayload } from "@elgato/streamdeck";
import { extrasPiReplies, type ExtrasKind } from "../core/extras-pi.js";
import { LightDialView } from "../core/lightdial.js";
import { pagerFor, RoomPageView } from "../core/roompage.js";
import type { Feedback } from "../core/strip.js";
import { hub, surfaceOf } from "./base.js";

function send(m: unknown): Promise<void> {
  return streamDeck.ui.sendToPropertyInspector(m as JsonValue);
}

/** The Light dial: a light, a room's lights or a scene's on a Stream Deck + dial. */
@action({ UUID: "com.zigmon.streamdeck.lightdial" })
export class LightDialAction extends SingletonAction<JsonObject> {
  private readonly views = new Map<string, LightDialView>();
  private readonly kind: ExtrasKind = "lightdial";

  override onWillAppear(ev: WillAppearEvent<JsonObject>): void {
    const a = ev.action;
    if (!a.isDial()) return;
    this.drop(a.id);
    const v = new LightDialView(hub(), {
      deckId: a.device.id,
      setFeedback: (fb: Feedback) => a.setFeedback(fb as FeedbackPayload),
      setTriggerDescription: (d) => a.setTriggerDescription(d),
      showAlert: () => a.showAlert(),
    }, ev.payload.settings);
    this.views.set(a.id, v);
    hub().watch(v);
    v.draw(true);
  }

  private drop(id: string): void {
    const v = this.views.get(id);
    if (!v) return;
    v.dispose();
    hub().unwatch(v);
    this.views.delete(id);
  }

  override onWillDisappear(ev: WillDisappearEvent<JsonObject>): void {
    this.drop(ev.action.id);
  }

  override onDidReceiveSettings(ev: DidReceiveSettingsEvent<JsonObject>): void {
    this.views.get(ev.action.id)?.setSettings(ev.payload.settings);
  }

  override onDialRotate(ev: DialRotateEvent<JsonObject>): void {
    this.views.get(ev.action.id)?.rotate(ev.payload.ticks, ev.payload.pressed === true);
  }

  override onDialDown(ev: DialDownEvent<JsonObject>): void {
    this.views.get(ev.action.id)?.dialDown();
  }

  override onDialUp(ev: DialUpEvent<JsonObject>): void {
    this.views.get(ev.action.id)?.dialUp();
  }

  override onTouchTap(ev: TouchTapEvent<JsonObject>): void {
    this.views.get(ev.action.id)?.touch();
  }

  override onPropertyInspectorDidAppear(_ev: PropertyInspectorDidAppearEvent<JsonObject>): void {
    void this.reply({ t: "hello" });
  }

  override onSendToPlugin(ev: SendToPluginEvent<JsonValue, JsonObject>): void {
    void this.reply(ev.payload);
  }

  private async reply(m: unknown): Promise<void> {
    for (const r of await extrasPiReplies(hub(), this.kind, m)) await send(r);
  }
}

/** A Room page key: a slot of the room shown, its title, or a key that goes to another room or page. */
@action({ UUID: "com.zigmon.streamdeck.roompage" })
export class RoomPageAction extends SingletonAction<JsonObject> {
  private readonly views = new Map<string, RoomPageView>();
  private readonly kind: ExtrasKind = "roompage";

  override onWillAppear(ev: WillAppearEvent<JsonObject>): void {
    const a = ev.action;
    this.drop(a.id);
    const coords = a.isKey() ? a.coordinates : undefined;
    const v = new RoomPageView(pagerFor(hub(), a.device.id), surfaceOf(a), ev.payload.settings, coords ? { column: coords.column, row: coords.row } : undefined);
    this.views.set(a.id, v);
    hub().watch(v);
    // every key of the page takes its place again: a new slot moves the others
    v.place();
    for (const o of this.views.values()) if (o !== v) o.place();
  }

  private drop(id: string): void {
    const v = this.views.get(id);
    if (!v) return;
    this.views.delete(id);
    hub().unwatch(v);
    v.dispose();
  }

  override onWillDisappear(ev: WillDisappearEvent<JsonObject>): void {
    this.drop(ev.action.id);
  }

  override onDidReceiveSettings(ev: DidReceiveSettingsEvent<JsonObject>): void {
    this.views.get(ev.action.id)?.setSettings(ev.payload.settings);
  }

  override onKeyDown(ev: KeyDownEvent<JsonObject>): void {
    this.views.get(ev.action.id)?.keyDown();
  }

  override onKeyUp(ev: KeyUpEvent<JsonObject>): void {
    this.views.get(ev.action.id)?.keyUp();
  }

  override onPropertyInspectorDidAppear(_ev: PropertyInspectorDidAppearEvent<JsonObject>): void {
    void this.reply({ t: "hello" });
  }

  override onSendToPlugin(ev: SendToPluginEvent<JsonValue, JsonObject>): void {
    void this.reply(ev.payload);
  }

  private async reply(m: unknown): Promise<void> {
    for (const r of await extrasPiReplies(hub(), this.kind, m)) await send(r);
  }
}
