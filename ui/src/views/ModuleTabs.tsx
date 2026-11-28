// The five module tabs.
//
// They are thin on purpose: the card layout, the switch, the keybind and the setting rows are
// `ModuleCard`'s, and the tab's own furniture is a single strip of context at the top. A tab
// that grew its own card markup is how the managed tree ended up with twenty near-copies of
// `ControlCardStyle`'s padding.
//
// The strip is what the tab is *for*, in the words the runtime already uses: the click engine's
// state on Combat, the overlay's on Render, the link's on Utility.

import type { ReactNode } from 'react';

import { Chip } from '../components/controls';
import { useHost } from '../host/HostProvider';
import { ModuleTab, tabSpec } from './ModuleTab';

/** A one-line status strip: a label, some chips, and an optional trailing note. */
function Strip({
  label,
  children,
  note,
}: {
  label: string;
  children: ReactNode;
  note?: string;
}) {
  return (
    <div className="strip">
      <span className="eyebrow">{label}</span>
      <div className="strip__chips">{children}</div>
      {note === undefined ? null : <span className="strip__note">{note}</span>}
    </div>
  );
}

export function CombatTab() {
  const host = useHost();
  const state = host.state;
  return (
    <>
      <Strip label="click engine" note="The stream is owned by Rust; this strip only reads it.">
        <Chip tone={state?.armed === true ? 'accent' : 'neutral'}>
          {state?.armed === true ? 'armed' : 'disarmed'}
        </Chip>
        <Chip tone={state?.clicking === true ? 'ok' : 'neutral'}>
          {state?.clicking === true ? 'clicking' : 'idle'}
        </Chip>
        <Chip tone={state?.canClick === true ? 'ok' : 'warn'}>
          {state?.canClick === true ? 'can click' : 'blocked'}
        </Chip>
        <Chip mono>{(state?.modulesOn ?? 0).toString()} on</Chip>
      </Strip>
      <ModuleTab spec={tabSpec('combat')} />
    </>
  );
}

export function RenderTab() {
  const host = useHost();
  const gtbOpen = host.bootstrap?.profile.showModuleList === true;
  return (
    <>
      <Strip label="overlay" note="Drawn by the bridge from the config frame, not by this window.">
        <Chip tone={host.state?.injected === true ? 'ok' : 'neutral'}>
          {host.state?.injected === true ? 'injected' : 'not injected'}
        </Chip>
        <Chip tone={gtbOpen ? 'accent' : 'neutral'}>
          {gtbOpen ? 'module list shown' : 'module list hidden'}
        </Chip>
        <Chip mono>{host.state?.version ?? 'no version'}</Chip>
      </Strip>
      <ModuleTab spec={tabSpec('render')} />
    </>
  );
}

export function UtilityTab() {
  const host = useHost();
  const bridge = host.bootstrap?.bridge;
  return (
    <>
      <Strip
        label="link"
        note={bridge?.failure ?? 'One socket carries state, commands and config.'}
      >
        <Chip tone={bridge?.connected === true ? 'ok' : 'warn'}>
          {bridge?.connected === true ? 'connected' : 'no link'}
        </Chip>
        <Chip mono>{bridge?.address ?? 'no address'}</Chip>
        <Chip tone={bridge?.usable === true ? 'ok' : 'warn'}>{bridge?.support ?? 'unknown'}</Chip>
      </Strip>
      <ModuleTab spec={tabSpec('utility')} />
    </>
  );
}

export function RiskyTab() {
  return (
    <>
      <Strip
        label="flagged"
        note="These change reach and knockback. Anticheats look for exactly this."
      >
        <Chip tone="danger">high detection risk</Chip>
        <Chip mono>server-side checks apply</Chip>
      </Strip>
      <ModuleTab spec={tabSpec('risky')} />
    </>
  );
}

export function BetaTab() {
  const host = useHost();
  const devMode = host.bootstrap?.profile.devMode === true;
  return (
    <>
      <Strip
        label="beta modules"
        note="These modules were not thoroughly tested. Use them at your own risk."
      >
        <Chip tone="warn">untested</Chip>
        <Chip tone={devMode ? 'accent' : 'neutral'}>
          {devMode ? 'dev mode on' : 'dev mode off'}
        </Chip>
      </Strip>
      <ModuleTab spec={tabSpec('beta')} />
    </>
  );
}
