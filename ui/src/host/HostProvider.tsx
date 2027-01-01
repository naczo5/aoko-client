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
// The switch set is the one field `bootstrap` alone cannot answer: a game hotkey flips a module
// inside the runtime, and only `aoko://state` carries the new `enabled` ids. So `modules` is the
// module document with each tick's live set applied, and it is what every switch reads. Without
// it the list kept the shipped snapshot, a module toggled in game still read off, and the press
// that followed sent `enabled: true` to something that was already on.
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
  /**
   * Handle a refusal where it happened. Returning `true` means the caller has already put the
   * question to the user — the config card's inline "Overwrite '…'?" is one — so the refusal
   * never reaches the shared slot, which carries only what the user cannot answer from here.
   */
  readonly onRefusal?: (error: CommandError) => boolean;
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
  /**
   * Every catalog module, with the live `enabled` of the last state event applied.
   *
   * The list is the snapshot's rows with the tick's switch set merged in, so a module a game
   * hotkey turned on reads on here — in the tab list, the detail pane and the search overlay —
   * within one tick.
   */
  readonly modules: ModuleState[];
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
   * The panic card's manual trigger: every switch off, the non-module flags cleared, the window
   * closed.
   *
   * One command, because a composition of `set_module_enabled` could only clear the catalog
   * switches: `RandomizationMode`, `ShowModuleList`, `ShowLogo` and `DiscordRpcEnabled` are not
   * modules, and the close used to land before any of it had been sent. Nothing is asked first: it
   * is the kill switch.
   */
  readonly panic: () => Promise<void>;
  /** Arms a capture for `target` (a module id, or `action:autoRod`). */
  readonly capture: (target: string) => Promise<void>;
  /** Applies a profile document the host returned, so every reader sees the clamp. */
  readonly adoptProfile: (document: ProfileDocument) => void;
  readonly adoptModules: (modules: ModuleState[]) => void;
  /**
   * Applies the config names a save or a delete just answered.
   *
   * The names live in the bootstrap document, and the config card renders them from there, so a
   * remount — which is every tab switch — cannot restore the list the window launched with. The
   * card that kept its own copy showed a deleted config again and lost the one just saved.
   */
  readonly adoptConfigs: (names: string[]) => void;
}

const HostContext = createContext<HostView | null>(null);

/** How long an armed capture waits before it gives the keyboard back. */
const CAPTURE_TIMEOUT_MS = 12_000;

/** What a window with no bootstrap yet reads; one shared array, so its identity never moves. */
const NO_MODULES: ModuleState[] = [];

/**
 * The module rows with one state event's `enabled` ids applied.
 *
 * Identity is kept when no switch moved, so a tick that changed nothing neither re-renders the
 * lists nor rebuilds the search overlay's hit list. The array is the event's own answer —
 * `enabled_ids` on the host side reads the same runtime switches `set_module_enabled` writes —
 * so a press that has just landed agrees with the next tick instead of being undone by it.
 */
function mergeEnabled(modules: ModuleState[], enabled: readonly string[]): ModuleState[] {
  const live = new Set(enabled);
  let changed = false;
  const next = modules.map((row) => {
    const on = live.has(row.id);
    if (row.enabled === on) {
      return row;
    }
    changed = true;
    return { ...row, enabled: on };
  });
  return changed ? next : modules;
}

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
  // A capture is a one-shot event. Keep it across batched state frames until applied.
  const [pendingCapture, setPendingCapture] = useState<Capture | null>(null);
  const mounted = useRef(true);
  // The capability revision the held `bootstrap` document was built from.
  //
  // Only that document knows which modules the attached bridge advertises, so a handshake that
  // lands after it was fetched leaves `Triggerbot` and `AutoTotem` disabled — and `Reload
  // Mappings` hidden — until something unrelated refetches. The event carries the revision, so
  // the listener below can refetch the moment it moves.
  const capabilitiesRevision = useRef<number | null>(null);

  const adoptProfile = useCallback((document: ProfileDocument) => {
    setBootstrap((current) => (current === null ? current : { ...current, profile: document }));
  }, []);

  const adoptModules = useCallback((modules: ModuleState[]) => {
    setBootstrap((current) => (current === null ? current : { ...current, modules }));
  }, []);

  const adoptConfigs = useCallback((names: string[]) => {
    setBootstrap((current) =>
      current === null ? current : { ...current, configs: { ...current.configs, names } },
    );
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
          const refusal = ipc.refusal(thrown);
          if (options?.onRefusal?.(refusal) !== true) {
            setError(refusal);
          }
        }
      }
    },
    [],
  );

  const reload = useCallback(async () => {
    await run(
      api.bootstrap,
      (value) => {
        capabilitiesRevision.current = value.state.capabilitiesRevision;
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
      setPendingCapture(null);
      setCapturing(target);
      await run(() => api.startKeybindCapture(target), undefined, {
        onRefusal: () => {
          setCapturing((current) => (current === target ? null : current));
          return false;
        },
      });
    },
    [api, run],
  );

  // Panic is one command, not a composition. Looping `set_module_enabled` over the armed rows could
  // only clear the catalog switches, so the profile-side half of the reset — `RandomizationMode`,
  // `ShowModuleList`, `ShowLogo`, `DiscordRpcEnabled`, the fight-status and Pixel Party flags — and
  // the 250 ms drain the final config frame needs both went missing, and the close on the last line
  // landed before anything had been sent. `reload` repaints the switches the reset cleared if this
  // window outlives the close the host runs on its own thread.
  const panic = useCallback(async (): Promise<void> => {
    await run(async () => {
      await api.panic();
      await reload();
    });
  }, [api, reload, run]);

  useEffect(() => {
    mounted.current = true;
    void reload();
    let dispose: (() => void) | null = null;
    void api.subscribe((event) => {
      if (!mounted.current) {
        return;
      }
      if (event.capture !== null) setPendingCapture(event.capture);
      setState(event);
      // A handshake that outran the window's `bootstrap` is the one thing a tick cannot fix on
      // its own: the support flags live in that document, not in the event, so a modern bridge
      // that arrived late left `Triggerbot`, `AutoTotem` and `Reload Mappings` disabled for the
      // session. The revision is the notice — refetch once per advance, never per tick.
      const seen = capabilitiesRevision.current;
      if (seen !== null && event.capabilitiesRevision !== seen) {
        capabilitiesRevision.current = event.capabilitiesRevision;
        void reload();
      }
      setBootstrap((current) => {
        if (current === null) {
          return current;
        }
        const modules = mergeEnabled(current.modules, event.enabled);
        return modules === current.modules ? current : { ...current, modules };
      });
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
  useEffect(() => {
    if (capturing === null || pendingCapture === null || pendingCapture.target !== capturing) {
      return;
    }
    const isAction = pendingCapture.target.startsWith('action:');
    const vk = ipc.captureValue(pendingCapture);
    setPendingCapture(null);
    setCapturing(null);
    void run(async () => {
      if (isAction) {
        const action = pendingCapture.target.slice('action:'.length);
        const keys = await api.setActionKeybind(action, vk);
        const profileField =
          action === 'autoRod'
            ? 'autoRodActionKey'
            : action === 'throwpot'
              ? 'throwpotActionKey'
              : action === 'blockIn'
                ? 'blockInActionKey'
                : 'clutchActionKey';
        setBootstrap((current) =>
          current === null
            ? current
            : {
                ...current,
                keybinds: keys,
                profile: { ...current.profile, [profileField]: vk },
              },
        );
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
      modules: bootstrap?.modules ?? NO_MODULES,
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
      adoptConfigs,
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
      adoptConfigs,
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
