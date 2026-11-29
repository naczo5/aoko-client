// The window's state: one bootstrap document, one event stream, one refusal slot.
//
// Everything below is the host's answer. A component that changes a setting calls `run`, which
// stores the refusal instead of throwing, and the caller repaints from the document the host
// returned — never from the value it asked for. That is the rule that keeps a slider honest:
// `update_profile` clamps, and the clamped document is what comes back.
//
// `state` is replaced on every `aoko://state` tick, twenty times a second, so the object this
// hook returns is new on every tick too. It is a document to render, never a dependency: an
// effect that lists `host` in its dependency array fires its command at the tick rate, which is
// what turned the window picker into a `list_targets` storm. `run`, `api`, `reload` and the
// adopters below never change identity, and those are what an effect may depend on.
//
// The refusal slot is one slot, and only a foreground action clears it. A read — a bootstrap
// reload, a target list — can report a failure but never wipes one, or the next successful poll
// would erase the injection error within fifty milliseconds of it appearing.

import {
  createContext,
  useCallback,
  useContext,
  useEffect,
  useMemo,
  useRef,
  useState,
  type ReactNode,
} from 'react';

import * as ipc from '../ipc/commands';
import type {
  Bootstrap,
  Capture,
  CommandError,
  ModuleState,
  ProfileDocument,
  StateEvent,
} from '../ipc/contract';
import { host as defaultHost, type HostApi } from './index';

/** What to keep, or let go, when one call finishes. */
export interface RunOptions {
  /**
   * Leave the refusal slot alone on success. Every read passes this: only a foreground action
   * supersedes the refusal a previous action raised, or a poll that succeeds would hide a
   * failure the user has not read yet.
   */
  readonly keepsRefusal?: boolean;
}

/**
 * What one `Connect` press decided.
 *
 * `ambiguous` means the scan found none of the game, or several: that is a choice only the user
 * can make, so the caller shows the picker. `failed` means the refusal slot already says why.
 */
export type ConnectOutcome = 'injected' | 'ambiguous' | 'failed';

/** What the window needs from the host. */
export interface HostView {
  readonly api: HostApi;
  readonly bootstrap: Bootstrap | null;
  readonly state: StateEvent | null;
  readonly error: CommandError | null;
  /** The keybind target a capture is armed for, if any. */
  readonly capturing: string | null;
  /** Runs one call, capturing a refusal instead of throwing. */
  readonly run: <T>(
    call: () => Promise<T>,
    onValue?: (value: T) => void,
    options?: RunOptions,
  ) => Promise<void>;
  readonly dismiss: () => void;
  readonly reload: () => Promise<void>;
  /**
   * The status press while disconnected: one scan, then one injection when exactly one process
   * is the game, so a single window is joined without opening the picker.
   */
  readonly connect: () => Promise<ConnectOutcome>;
  /**
   * The panic card's manual trigger: every switch off, then the window closed.
   *
   * The host registers no `panic` command, so this is the two commands it does register, in the
   * order panic needs them. Nothing is asked first: it is the kill switch.
   */
  readonly panic: () => Promise<void>;
  /** Arms a capture for `target` (a module id, or `action:autoRod`). */
  readonly capture: (target: string) => Promise<void>;
  /** Applies a profile document the host returned, so every reader sees the clamp. */
  readonly adoptProfile: (document: ProfileDocument) => void;
  readonly adoptModules: (modules: ModuleState[]) => void;
}

const HostContext = createContext<HostView | null>(null);

/** How long an armed capture waits before it gives the keyboard back. */
const CAPTURE_TIMEOUT_MS = 12_000;

export function HostProvider({
  children,
  api = defaultHost,
}: {
  children: ReactNode;
  api?: HostApi;
}) {
  const [bootstrap, setBootstrap] = useState<Bootstrap | null>(null);
  const [state, setState] = useState<StateEvent | null>(null);
  const [error, setError] = useState<CommandError | null>(null);
  const [capturing, setCapturing] = useState<string | null>(null);
  const mounted = useRef(true);

  const adoptProfile = useCallback((document: ProfileDocument) => {
    setBootstrap((current) => (current === null ? current : { ...current, profile: document }));
  }, []);

  const adoptModules = useCallback((modules: ModuleState[]) => {
    setBootstrap((current) => (current === null ? current : { ...current, modules }));
  }, []);

  const run = useCallback(
    async <T,>(
      call: () => Promise<T>,
      onValue?: (value: T) => void,
      options?: RunOptions,
    ): Promise<void> => {
      try {
        const value = await call();
        if (!mounted.current) {
          return;
        }
        if (options?.keepsRefusal !== true) {
          setError(null);
        }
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
    await run(
      api.bootstrap,
      (value) => {
        setBootstrap(value);
        setState(value.state);
      },
      { keepsRefusal: true },
    );
  }, [api, run]);

  const connect = useCallback(async (): Promise<ConnectOutcome> => {
    try {
      const targets = await api.listTargets();
      // `likely` is the platform's own `confidence >= 60`, the flag that already means
      // "auto-selectable". One of them is the game and nothing is left to choose; zero or several
      // is a decision the window puts to the user.
      const detected = targets.filter((target) => target.likely);
      if (detected.length !== 1) {
        return 'ambiguous';
      }
      const only = detected[0];
      await api.injectTarget(only.pid, only.version);
      if (mounted.current) {
        setError(null);
        void reload();
      }
      return 'injected';
    } catch (thrown) {
      if (mounted.current) {
        setError(ipc.refusal(thrown));
      }
      return 'failed';
    }
  }, [api, reload]);

  const capture = useCallback(
    async (target: string) => {
      await run(
        () => api.startKeybindCapture(target),
        (label) => setCapturing(label ?? target),
      );
    },
    [api, run],
  );

  // Panic is a composition, not a command: the host exposes one switch per module and the window
  // controls, so the kill switch is those two in the order panic needs them — disarm through the
  // same `set_module_enabled` the switches use (which is what stops the loops), then close the
  // window the way the panic key's close sink does. A module that refuses does not hold the
  // window open: a kill switch one refusal can block is not one.
  const panic = useCallback(async (): Promise<void> => {
    const modules = bootstrap?.modules ?? [];
    const armed = modules.filter((row) => row.enabled);
    const next = [...modules];
    await run(async () => {
      let refused: unknown = null;
      for (const row of armed) {
        try {
          const state = await api.setModuleEnabled(row.id, false);
          const at = next.findIndex((item) => item.id === state.id);
          if (at !== -1) {
            next[at] = state;
          }
        } catch (thrown) {
          refused ??= thrown;
        }
      }
      adoptModules(next);
      await api.windowControl('close');
      if (refused !== null) {
        throw refused;
      }
    });
  }, [adoptModules, api, bootstrap, run]);

  useEffect(() => {
    mounted.current = true;
    void reload();
    let dispose: (() => void) | null = null;
    void api.subscribe((event) => {
      if (mounted.current) {
        setState(event);
      }
    }).then((stop) => {
      dispose = stop;
    });
    return () => {
      mounted.current = false;
      dispose?.();
    };
  }, [api, reload]);

  // A capture ends on the key press that records it — or on Escape, which the host reports as
  // an unbind — or on the timeout, so a lost press cannot leave the window armed for ever.
  const pendingCapture: Capture | null = state?.capture ?? null;
  useEffect(() => {
    if (capturing === null || pendingCapture === null || pendingCapture.target !== capturing) {
      return;
    }
    const isAction = pendingCapture.target.startsWith('action:');
    const vk = ipc.captureValue(pendingCapture);
    setCapturing(null);
    void run(async () => {
      if (isAction) {
        const keys = await api.setActionKeybind(pendingCapture.target.slice('action:'.length), vk);
        setBootstrap((current) => (current === null ? current : { ...current, keybinds: keys }));
      } else {
        const module = await api.setModuleKeybind(pendingCapture.target, vk);
        setBootstrap((current) =>
          current === null
            ? current
            : { ...current, modules: current.modules.map((row) => (row.id === module.id ? module : row)) },
        );
      }
    });
  }, [api, capturing, pendingCapture, run]);

  useEffect(() => {
    if (capturing === null) {
      return;
    }
    const timer = window.setTimeout(() => {
      setCapturing(null);
      void run(() => api.cancelKeybindCapture());
    }, CAPTURE_TIMEOUT_MS);
    return () => window.clearTimeout(timer);
  }, [api, capturing, run]);

  const view = useMemo<HostView>(
    () => ({
      api,
      bootstrap,
      state,
      error,
      capturing,
      run,
      dismiss: () => setError(null),
      reload,
      connect,
      panic,
      capture,
      adoptProfile,
      adoptModules,
    }),
    [
      api,
      bootstrap,
      state,
      error,
      capturing,
      run,
      reload,
      connect,
      panic,
      capture,
      adoptProfile,
      adoptModules,
    ],
  );

  return <HostContext.Provider value={view}>{children}</HostContext.Provider>;
}

/** The host view. Throws when a component is rendered outside the provider. */
export function useHost(): HostView {
  const value = useContext(HostContext);
  if (value === null) {
    throw new Error('useHost must be used inside <HostProvider>');
  }
  return value;
}
