// The one place the window talks to the host.
//
// `bootstrap()` fills the first paint; `aoko://state` keeps it current. Every call goes through
// `run`, which captures the host's refusal instead of letting a rejected promise reach a
// component — a button that cannot work says why, in the host's own sentence.

import { useCallback, useEffect, useRef, useState } from 'react';
import { listen, type UnlistenFn } from '@tauri-apps/api/event';

import * as ipc from '../ipc/commands';
import { STATE_EVENT, type Bootstrap, type CommandError, type StateEvent } from '../ipc/contract';

export interface HostView {
  /** The startup payload, `null` until the first call returns. */
  readonly bootstrap: Bootstrap | null;
  /** The newest snapshot, `null` before the first event. */
  readonly state: StateEvent | null;
  /** The last refusal, rendered in the banner and cleared by the next success. */
  readonly error: CommandError | null;
  /** Runs one host call, capturing a refusal instead of throwing. */
  readonly run: <T>(call: () => Promise<T>, onValue?: (value: T) => void) => Promise<void>;
  /** Clears the banner. */
  readonly dismiss: () => void;
  /** Reloads the startup payload, after a config load changed the profile. */
  readonly reload: () => Promise<void>;
  /** How many events have arrived, which is how a test can tell the stream is live. */
  readonly eventCount: number;
}

export function useHost(): HostView {
  const [bootstrapPayload, setBootstrap] = useState<Bootstrap | null>(null);
  const [state, setState] = useState<StateEvent | null>(null);
  const [error, setError] = useState<CommandError | null>(null);
  const [eventCount, setEventCount] = useState(0);
  const mounted = useRef(true);

  const run = useCallback(
    async <T,>(call: () => Promise<T>, onValue?: (value: T) => void): Promise<void> => {
      try {
        const value = await call();
        if (!mounted.current) {
          return;
        }
        setError(null);
        onValue?.(value);
      } catch (thrown) {
        if (mounted.current) {
          setError(ipc.refusal(thrown));
        }
      }
    },
    [],
  );

  const reload = useCallback(async () => {
    await run(ipc.bootstrap, (value) => {
      setBootstrap(value);
      setState(value.state);
    });
  }, [run]);

  useEffect(() => {
    mounted.current = true;
    void reload();

    let unlisten: UnlistenFn | null = null;
    void listen<StateEvent>(STATE_EVENT, (event) => {
      if (!mounted.current) {
        return;
      }
      setState(event.payload);
      setEventCount((count) => count + 1);
    }).then((dispose) => {
      unlisten = dispose;
    });

    return () => {
      mounted.current = false;
      unlisten?.();
    };
  }, [reload]);

  return {
    bootstrap: bootstrapPayload,
    state,
    error,
    run,
    dismiss: () => setError(null),
    reload,
    eventCount,
  };
}
