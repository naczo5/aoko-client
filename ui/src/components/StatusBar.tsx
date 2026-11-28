// The link line: connection, version, the switch count and the click counters.

import type { HostInfo, StateEvent } from '../ipc/contract';

interface Props {
  readonly state: StateEvent | null;
  readonly host: HostInfo | null;
  readonly eventCount: number;
}

export function StatusBar({ state, host, eventCount }: Props) {
  const link = state?.connected === true ? 'connected' : 'offline';
  const failure = state?.linkFailure;
  const notes = state?.notes ?? [];

  return (
    <header className="status" data-testid="status-bar">
      <div className="status__brand">
        <span className="status__mark" aria-hidden="true" />
        <span className="status__title">Aoko</span>
        <span className="status__version">{host?.version ?? '—'}</span>
      </div>
      <dl className="status__facts">
        <div>
          <dt>Bridge</dt>
          <dd className={state?.connected === true ? 'ok' : 'dim'}>{link}</dd>
        </div>
        <div>
          <dt>Client</dt>
          <dd className="dim">{state?.version ?? '—'}</dd>
        </div>
        <div>
          <dt>Modules</dt>
          <dd>{state?.modulesOn ?? 0}</dd>
        </div>
        <div>
          <dt>Clicks</dt>
          <dd>{state?.stats.totalClicks ?? 0}</dd>
        </div>
        <div>
          <dt>Events</dt>
          <dd className="dim">{eventCount}</dd>
        </div>
      </dl>
      {failure !== undefined && failure !== null ? (
        <p className="status__warning" role="status">
          {failure.message}
        </p>
      ) : null}
      {notes.map((note) => (
        <p className="status__note" key={note}>
          {note}
        </p>
      ))}
    </header>
  );
}
