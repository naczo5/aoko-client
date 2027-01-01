// Accounts: the live session, the saved accounts, and the ways in.
//
// The two session commands are bridge round-trips (`account.getSession` / `account.restoreSession`)
// and answer with the host's own sentence — "Signed in as X." — which is what the session card
// shows. `accountUse` is also a bridge round-trip (`account.setSession`) and answers with the
// bridge's sentence; the list repaints from a follow-up `accountList` because the switch moved
// the row's last-used stamp. The store commands (`accountList`, `accountAddOffline`,
// `accountRemove`, `accountImport*`) only touch `accounts.json` — they never need the bridge,
// so they stay enabled while disconnected.
//
// Import is one flow with a file/paste toggle, matching the IAS mod. The format is auto-detected
// per record: browser cookie exports (Netscape/header), Localts M.C tokens, MSA refresh tokens,
// MCA JWTs, mcToken JSON. Multi-line paste imports each line separately; multi-account files are
// split by Source:/Netscape headers or --- separators; folders are scanned for
// .txt/.json/.cookies/.cookie files. The result shows imported/failed/duplicate counts.
//
// A build without the accounts.json store refuses `account_list` with `notBacked`. That refusal is
// rendered inside the list card, not in the shared banner: the list is the one place the reason
// matters, and an empty list must never read as "you have no accounts". Row answers are validated
// field by field (`accountList` is `unknown[]` — the rows are not part of the pinned IPC
// contract), so a malformed row is dropped rather than rendered as `undefined`.
//
// Removing an account asks for confirmation first: the row may be the only copy of a refresh
// token, and the Settings tab's config delete uses the same inline Confirm/Cancel pattern for
// the same reason.

import { useCallback, useEffect, useState } from 'react';

import { Card, EmptyState } from '../components/Card';
import { Button, TextArea, TextInput } from '../components/controls';
import { useHost } from '../host/HostProvider';
import type { ImportResult } from '../ipc/commands';

/**
 * One saved account, as the host sends it.
 *
 * Declared here rather than in `ipc/contract.ts` on purpose: that file mirrors the Rust DTOs the
 * drift test pins, and the account row has no pinned Rust shape yet.
 */
interface AccountRow {
  id: string;
  name: string;
  uuid: string;
  source: string;
  addedAt: string;
  lastUsedAt?: string;
  hasRefresh: boolean;
  displayLabel: string;
}

/** The import card's input mode. */
type ImportMode = 'file' | 'paste';

export function AccountsTab() {
  const host = useHost();
  const linked = host.state?.connected === true;

  /** The session card's answer, in the host's own words. */
  const [session, setSession] = useState<string | null>(null);
  /** The saved rows; `null` until the first list answer or refusal arrives. */
  const [accounts, setAccounts] = useState<AccountRow[] | null>(null);
  /** The list command's refusal, rendered in the card instead of the shared banner. */
  const [listError, setListError] = useState<string | null>(null);
  /** What the last row action (use, remove) answered. */
  const [notice, setNotice] = useState<string | null>(null);
  /** The row awaiting remove confirmation, `null` when no remove is pending. */
  const [pendingRemove, setPendingRemove] = useState<string | null>(null);
  const [name, setName] = useState('');
  const [addNotice, setAddNotice] = useState<string | null>(null);
  /** The import card's mode toggle. */
  const [importMode, setImportMode] = useState<ImportMode>('file');
  const [importPath, setImportPath] = useState('');
  const [importText, setImportText] = useState('');
  /** The last import result, rendered as a summary line. */
  const [importResult, setImportResult] = useState<ImportResult | null>(null);

  /** Repaints the list from a store answer, never from a local edit. */
  const adoptRows = useCallback((rows: unknown[]): void => {
    setAccounts(parseAccountRows(rows));
    setListError(null);
    setPendingRemove(null);
  }, []);

  const refresh = useCallback((): void => {
    void host.run(() => host.api.accountList(), adoptRows, {
      // A read, so a success leaves the banner's refusal slot alone; the read's own refusal is
      // rendered in the card, because the list is the one place the reason matters.
      keepsRefusal: true,
      onRefusal: (refusal) => {
        setAccounts(null);
        setListError(refusal.message);
        return true;
      },
    });
  }, [host.run, host.api, adoptRows]);

  // The list is fetched on mount. `run` and `api` never change identity (see HostProvider), so
  // this fires once per mount, not on every state tick.
  useEffect(() => {
    refresh();
  }, [refresh]);

  const showCurrent = (): void => {
    void host.run(
      () => host.api.accountGetSession(),
      (message) => setSession(message),
    );
  };

  const restoreOriginal = (): void => {
    void host.run(
      () => host.api.accountRestoreSession(),
      (message) => setSession(message),
    );
  };

  const useAccount = (account: AccountRow): void => {
    setNotice(null);
    void host.run(
      () => host.api.accountUse(account.id),
      (message) => {
        setNotice(message);
        // The switch moved the row's last-used stamp; the list repaints from the host.
        refresh();
      },
    );
  };

  const confirmRemove = (account: AccountRow): void => {
    setNotice(null);
    void host.run(
      () => host.api.accountRemove(account.id),
      (rows) => {
        adoptRows(rows);
        setNotice(`Removed ${account.displayLabel}.`);
      },
    );
  };

  const addOffline = (): void => {
    const typed = name.trim();
    setAddNotice(null);
    void host.run(
      () => host.api.accountAddOffline(typed),
      (rows) => {
        adoptRows(rows);
        setAddNotice(`Added ${typed}.`);
        setName('');
      },
    );
  };

  const runImport = (): void => {
    setImportResult(null);
    const onResult = (result: ImportResult): void => {
      setImportResult(result);
      // The import moved the list; repaint from the host.
      refresh();
      if (importMode === 'paste') {
        setImportText('');
      } else {
        setImportPath('');
      }
    };
    if (importMode === 'paste') {
      void host.run(() => host.api.accountImportPaste(importText), onResult);
    } else {
      void host.run(() => host.api.accountImportPath(importPath.trim()), onResult);
    }
  };

  const browseForFile = (): void => {
    void host.api.pickImportFile().then((path) => {
      if (path !== null) {
        setImportPath(path);
      }
    });
  };

  const importDisabled =
    importMode === 'paste' ? importText.trim() === '' : importPath.trim() === '';

  return (
    <>
      <Card title="Game session">
        <div className="configrow">
          <Button
            variant="ghost"
            onClick={showCurrent}
            disabled={!linked}
            reason="Connect to Minecraft first."
          >
            Show Current
          </Button>
          <Button
            variant="ghost"
            onClick={restoreOriginal}
            disabled={!linked}
            reason="Connect to Minecraft first."
          >
            Restore Original
          </Button>
        </div>
        {session === null ? null : <p className="status-line">{session}</p>}
      </Card>

      <Card title="Saved accounts">
        {listError !== null ? (
          <p className="status-line">{listError}</p>
        ) : accounts === null ? (
          <p className="status-line">Loading…</p>
        ) : accounts.length === 0 ? (
          <EmptyState title="No saved accounts yet." />
        ) : (
          <div className="blocks__list">
            {accounts.map((account) => (
              <div key={account.id} className="blocks__row">
                <span
                  className="blocks__name"
                  title={account.uuid === '' ? undefined : account.uuid}
                >
                  {account.displayLabel}
                </span>
                {account.source === '' ? null : (
                  <span className="readout__label" data-source={account.source}>
                    {account.source}
                  </span>
                )}
                <span className="readout__label">{lastUsed(account.lastUsedAt)}</span>
                {pendingRemove === account.id ? (
                  <>
                    <span className="readout__label">Remove {account.displayLabel}?</span>
                    <Button
                      variant="danger"
                      onClick={() => confirmRemove(account)}
                      ariaLabel={`Confirm remove ${account.displayLabel}`}
                    >
                      Confirm
                    </Button>
                    <Button
                      variant="ghost"
                      onClick={() => setPendingRemove(null)}
                      ariaLabel={`Cancel remove ${account.displayLabel}`}
                    >
                      Cancel
                    </Button>
                  </>
                ) : (
                  <>
                    <Button
                      variant="ghost"
                      onClick={() => useAccount(account)}
                      disabled={!linked}
                      reason="Connect to Minecraft first."
                      ariaLabel={`Use ${account.displayLabel}`}
                    >
                      Use
                    </Button>
                    <Button
                      variant="danger"
                      onClick={() => setPendingRemove(account.id)}
                      ariaLabel={`Remove ${account.displayLabel}`}
                    >
                      Remove
                    </Button>
                  </>
                )}
              </div>
            ))}
          </div>
        )}
        {notice === null ? null : <p className="status-line">{notice}</p>}
      </Card>

      <Card title="Add offline account">
        <div className="configrow">
          <TextInput label="Username" value={name} onChange={setName} placeholder="Steve" />
          <Button
            variant="primary"
            onClick={addOffline}
            disabled={name.trim() === ''}
            reason="Enter a username first."
          >
            Add
          </Button>
        </div>
        {addNotice === null ? null : <p className="status-line">{addNotice}</p>}
      </Card>

      <Card title="Import accounts">
        <div className="configrow">
          <Button
            variant={importMode === 'file' ? 'primary' : 'ghost'}
            onClick={() => setImportMode('file')}
            ariaLabel="Import from file or folder"
          >
            From file
          </Button>
          <Button
            variant={importMode === 'paste' ? 'primary' : 'ghost'}
            onClick={() => setImportMode('paste')}
            ariaLabel="Import from pasted text"
          >
            Paste
          </Button>
        </div>
        {importMode === 'file' ? (
          <div className="configrow">
            <TextInput
              label="File or folder path"
              value={importPath}
              onChange={setImportPath}
              placeholder="path/to/cookies.txt or folder/"
              mono
            />
            <Button
              variant="ghost"
              onClick={browseForFile}
              ariaLabel="Browse for import file"
            >
              Browse
            </Button>
            <Button
              variant="primary"
              onClick={runImport}
              disabled={importDisabled}
              reason="Enter a file or folder path first."
            >
              Import
            </Button>
          </div>
        ) : (
          <div className="configrow">
            <TextArea
              label="Cookie or token text"
              value={importText}
              onChange={setImportText}
              placeholder={'Paste a cookie export, token, or multiple lines — one account per line.\nFormat is detected automatically.'}
              mono
              rows={4}
            />
            <Button
              variant="primary"
              onClick={runImport}
              disabled={importDisabled}
              reason="Paste some cookie or token text first."
            >
              Import
            </Button>
          </div>
        )}
        {importResult === null ? null : (
          <>
            <p className="status-line">{importResult.summary}</p>
            {importResult.failures.map((f) => (
              <p key={f.label} className="status-line">
                {f.label}: {f.reason}
              </p>
            ))}
          </>
        )}
      </Card>
    </>
  );
}

/**
 * One row of a list answer, validated field by field.
 *
 * Only the identity fields are required; everything else defaults. A host that sends the raw
 * store row — before the computed `displayLabel` / `hasRefresh` exist on the wire — still renders
 * instead of every row being dropped, and a row with no usable id or name is the only one dropped
 * rather than shown as `undefined`.
 */
function parseAccountRow(value: unknown): AccountRow | null {
  if (typeof value !== 'object' || value === null) {
    return null;
  }
  const { id, name, uuid, source, addedAt, lastUsedAt, hasRefresh, displayLabel } =
    value as Record<string, unknown>;
  if (typeof id !== 'string' || id.trim() === '' || typeof name !== 'string' || name.trim() === '') {
    return null;
  }
  return {
    id,
    name,
    uuid: typeof uuid === 'string' ? uuid : '',
    source: typeof source === 'string' ? source : '',
    addedAt: typeof addedAt === 'string' ? addedAt : '',
    lastUsedAt: typeof lastUsedAt === 'string' ? lastUsedAt : undefined,
    hasRefresh: typeof hasRefresh === 'boolean' ? hasRefresh : false,
    displayLabel: typeof displayLabel === 'string' && displayLabel !== '' ? displayLabel : name,
  };
}

function parseAccountRows(values: unknown[]): AccountRow[] {
  return values.map(parseAccountRow).filter((row): row is AccountRow => row !== null);
}

/** The row's last-used line: when it was last switched to, or that it never was. */
function lastUsed(iso: string | undefined): string {
  if (iso === undefined || iso === '') {
    return 'Never used';
  }
  const date = new Date(iso);
  return Number.isNaN(date.getTime()) ? iso : `Last used ${date.toLocaleString()}`;
}
