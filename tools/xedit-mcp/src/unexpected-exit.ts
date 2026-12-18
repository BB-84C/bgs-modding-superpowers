import { spawn } from 'node:child_process';
import type { DaemonAdapter } from './daemon-adapter.js';

export type ExitFact = { exitCode: number | null; exitedAt: string; timeSource?: 'process' | 'observed' };
export type UnexpectedExit = ExitFact & {
  daemonPid: number;
  lastCommand: string | null;
  receipt: 'none' | 'pending' | 'ok' | 'error' | 'transport_error';
  lastReceiptAt?: string;
  daemonCode?: string;
};
export type ExitObserver = (pid: number, ticks: string | undefined, notify: (fact: ExitFact) => void) => () => void;

// The daemon is not a Node child. Keep one read-only Windows process handle
// from attachment until it exits; trying Get-Process after exit loses its code.
// A pinned parent handle ends observation if the MCP disappears. Never stop or
// signal the editor, request any token, or open a recycled PID as the owner.
export const observeExit: ExitObserver = (pid, ticks, notify) => {
  if (process.platform !== 'win32' || pid === process.pid || !Number.isSafeInteger(pid) || pid <= 0 || !ticks || !/^\d{18}$/.test(ticks)) return () => {};
  const source = `
    $ErrorActionPreference='Stop'
    $p=Get-Process -Id ${pid}
    $null=$p.SafeHandle
    if ([string]$p.StartTime.ToUniversalTime().Ticks -cne '${ticks}') { exit 2 }
    $parent=Get-Process -Id ${process.pid}
    $null=$parent.SafeHandle
    while (!$p.WaitForExit(500)) { if ($parent.HasExited) { exit 0 } }
    [pscustomobject]@{exitCode=$p.ExitCode;exitedAt=$p.ExitTime.ToUniversalTime().ToString('o')}|ConvertTo-Json -Compress
  `;
  const child=spawn('pwsh',['-NoProfile','-NonInteractive','-EncodedCommand',Buffer.from(source,'utf16le').toString('base64')],{windowsHide:true,stdio:['pipe','pipe','ignore']});
  let text='',cancelled=false;
  child.stdin.end();
  child.unref();
  // A monitor must not keep the MCP alive after its stdio client exits.
  (child.stdout as typeof child.stdout & { unref?: () => void }).unref?.();
  child.stdout.setEncoding('utf8');
  child.stdout.on('data',chunk=>{ if(text.length<1024) text+=chunk; });
  child.on('error',()=>{}); // Existing status liveness checks remain the fallback.
  child.once('close',code=>{
    if (cancelled || code!==0 || text.length>1024) return;
    let fact: ExitFact;
    try { fact=JSON.parse(text.trim()); } catch { return; }
    if(Number.isInteger(fact?.exitCode) && typeof fact?.exitedAt==='string' && Number.isFinite(Date.parse(fact.exitedAt)))
      notify({exitCode:fact.exitCode, exitedAt:fact.exitedAt, timeSource:'process'});
  });
  return ()=>{ cancelled=true; if(child.exitCode===null && !child.killed) child.kill(); };
};

export class ExitJournal {
  private last?: Pick<UnexpectedExit,'lastCommand'|'receipt'|'lastReceiptAt'|'daemonCode'>;
  constructor(private readonly pid:number) {}
  snapshot(fact:ExitFact):UnexpectedExit {
    return {...fact,daemonPid:this.pid,...(this.last??{lastCommand:null,receipt:'none' as const})};
  }
  wrap(adapter: DaemonAdapter):DaemonAdapter {
    return {call:async request=>{
      const line: NonNullable<ExitJournal['last']>={lastCommand:request.command,receipt:'pending'};
      this.last=line;
      try {
        const reply=await adapter.call(request);
        line.receipt=reply.ok?'ok':'error';
        if(!reply.ok)line.daemonCode=reply.error.code;
        return reply;
      }catch(error){line.receipt='transport_error';throw error;}
      finally{line.lastReceiptAt=new Date().toISOString();}
    }};
  }
}
