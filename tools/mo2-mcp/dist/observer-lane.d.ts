export declare const OBSERVER_TOOL = "mo2_observe_target";
/** Binding/plan/apply keep their serial queue. Observer I/O limits and refusals
 * live in its handler so common dispatch still validates and audits the call. */
export declare function createToolCallScheduler(): <T>(name: string, invoke: () => Promise<T>) => Promise<T>;
