// The config row: load, save, delete, and the two bridge commands that need no store.

import { useState } from 'react';

import type { BridgeStatus, Configs, CollectionStatus } from '../ipc/contract';

interface Props {
  readonly configs: Configs;
  readonly bridge: BridgeStatus;
  readonly accounts: CollectionStatus;
  readonly servers: CollectionStatus;
  readonly onLoad: (name: string) => void;
  readonly onSave: (name: string) => void;
  readonly onDelete: (name: string) => void;
  readonly onOpenFolder: () => void;
  readonly onGetSession: () => void;
  readonly onRestoreSession: () => void;
  readonly onReloadMappings: () => void;
  readonly onJoin: (host: string, port: number) => void;
}

export function ConfigPanel(props: Props) {
  const [name, setName] = useState('');
  const [address, setAddress] = useState('mc.example.net:25565');
  const canWrite = props.configs.supported;

  return (
    <section className="panel" data-testid="config-panel">
      <h2 className="panel__title">Configs</h2>
      <div className="panel__row">
        <input
          className="text"
          value={name}
          placeholder="Config name"
          onChange={(event) => setName(event.target.value)}
        />
        <button
          type="button"
          className="button"
          disabled={!canWrite || name.trim().length === 0}
          onClick={() => props.onSave(name.trim())}
        >
          Save
        </button>
        <button type="button" className="button" disabled={!canWrite} onClick={() => props.onOpenFolder()}>
          Open folder
        </button>
      </div>
      {props.configs.error !== null ? (
        <p className="panel__refusal">{props.configs.error}</p>
      ) : null}
      <ul className="list">
        {props.configs.names.map((configName) => (
          <li className="list__row" key={configName}>
            <span className="list__label">{configName}</span>
            <button type="button" className="button button--small" onClick={() => props.onLoad(configName)}>
              Load
            </button>
            <button
              type="button"
              className="button button--small button--danger"
              onClick={() => props.onDelete(configName)}
            >
              Delete
            </button>
          </li>
        ))}
        {props.configs.names.length === 0 ? <li className="list__empty">No saved configs</li> : null}
      </ul>

      <h2 className="panel__title">Session</h2>
      <div className="panel__row">
        <button type="button" className="button" onClick={() => props.onGetSession()}>
          Refresh session
        </button>
        <button type="button" className="button" onClick={() => props.onRestoreSession()}>
          Restore launch account
        </button>
        <button type="button" className="button" onClick={() => props.onReloadMappings()}>
          Reload mappings
        </button>
      </div>
      <div className="panel__row">
        <input className="text" value={address} onChange={(event) => setAddress(event.target.value)} />
        <button
          type="button"
          className="button"
          onClick={() => {
            const [hostPart, portPart] = address.split(':');
            props.onJoin(hostPart ?? '', Number(portPart ?? '25565'));
          }}
        >
          Join
        </button>
      </div>

      <h2 className="panel__title">Saved rows</h2>
      <p className="panel__refusal">
        Accounts: {props.accounts.supported ? 'ready' : (props.accounts.reason ?? 'unsupported')}
      </p>
      <p className="panel__refusal">
        Servers: {props.servers.supported ? 'ready' : (props.servers.reason ?? 'unsupported')}
      </p>
      <p className="panel__note">
        Bridge actions advertised: {props.bridge.actions.length === 0 ? 'none' : props.bridge.actions.join(', ')}
      </p>
    </section>
  );
}
