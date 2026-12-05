export const OBSERVER_TOOL = "mo2_observe_target";

/** Binding/plan/apply keep their serial queue. Observer I/O limits and refusals
 * live in its handler so common dispatch still validates and audits the call. */
export function createToolCallScheduler() {
  let bindingQueue: Promise<unknown> = Promise.resolve();
  return function schedule<T>(name: string, invoke: () => Promise<T>): Promise<T> {
    if (name === OBSERVER_TOOL) return invoke();
    const call = bindingQueue.then(invoke);
    bindingQueue = call.catch(() => undefined);
    return call;
  };
}
