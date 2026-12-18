"""Bounded Windows same-connection read-only peer observation component.

Host-owned policy and live pinned handles are injected by a trusted supervisor.
The tool-call-shaped request carries only a target_id. No handle discovery or
process reopen by claimed PID is performed here.
"""
import ctypes as c
import json
import re
import time
from ctypes import wintypes as w
from dataclasses import dataclass
from pathlib import PureWindowsPath
from uuid import uuid4

INVALID=c.c_void_p(-1).value
AGAIN={232,536}  # ERROR_NO_DATA, ERROR_PIPE_LISTENING
BROKEN={109,233}  # ERROR_BROKEN_PIPE, ERROR_PIPE_NOT_CONNECTED
MAX=4096

class Refusal(RuntimeError):
    def __init__(self,code,winerror=None):
        super().__init__(code);self.code=code;self.winerror=winerror

class Win:
    def __init__(self):
        self.k=c.WinDLL('kernel32',use_last_error=True);P=c.c_void_p;H=w.HANDLE;D=w.DWORD;DP=c.POINTER(D);F=c.POINTER(w.FILETIME);S=w.LPCWSTR;B=w.BOOL
        for n,args,out in (
            ('CreateFileW',[S,D,D,P,D,D,H],H),('CreateNamedPipeW',[S,D,D,D,D,D,D,P],H),
            ('ConnectNamedPipe',[H,P],B),('SetNamedPipeHandleState',[H,DP,DP,DP],B),
            ('GetNamedPipeServerProcessId',[H,DP],B),('ReadFile',[H,P,D,DP,P],B),('WriteFile',[H,P,D,DP,P],B),
            ('GetProcessId',[H],D),('GetProcessTimes',[H,F,F,F,F],B),('QueryFullProcessImageNameW',[H,D,w.LPWSTR,DP],B),
            ('WaitForSingleObject',[H,D],D),('CloseHandle',[H],B)):
            fn=getattr(self.k,n);fn.argtypes=args;fn.restype=out
    @staticmethod
    def need(check,code):
        if not check:raise Refusal(code,c.get_last_error())
    def identity(self,process):
        k=self.k;self.need(k.WaitForSingleObject(process,0)==258,'pinned_process_not_live');pid=k.GetProcessId(process);self.need(pid>0,'pinned_pid_unavailable');f=[w.FILETIME()for _ in range(4)];self.need(k.GetProcessTimes(process,*(c.byref(z)for z in f)),'pinned_birth_unavailable');n=w.DWORD(32768);s=c.create_unicode_buffer(n.value);self.need(k.QueryFullProcessImageNameW(process,0,s,c.byref(n)),'pinned_image_unavailable');self.need(k.WaitForSingleObject(process,0)==258,'pinned_process_not_live');birth=(f[0].dwHighDateTime<<32)|f[0].dwLowDateTime
        if birth<=0 or not PureWindowsPath(s.value).is_absolute():raise Refusal('pinned_identity_incomplete')
        return Identity(int(pid),birth,s.value)
    def peer(self,pipe,process,expect):
        # Query PID from this exact still-open connected handle, then from the
        # original retained process handle; forbid post hoc OpenProcess by PID.
        pid=w.DWORD();self.need(self.k.GetNamedPipeServerProcessId(pipe,c.byref(pid)),'pipe_peer_unavailable')
        if pid.value!=expect.pid:raise Refusal('pipe_peer_pid_mismatch')
        got=self.identity(process)
        if got.pid!=pid.value:raise Refusal('retained_process_pid_mismatch')
        if got.image.casefold()!=expect.image.casefold():raise Refusal('retained_process_image_mismatch')
        if got.birth!=expect.birth:raise Refusal('retained_process_birth_mismatch')
        return got
    def connect_once(self,n):
        # OPEN_EXISTING; SQOS present with SecurityIdentification only.
        h=self.k.CreateFileW(n,0xc0000000,0,None,3,0x110000,None)
        self.need(h not in (None,0,INVALID),'owned_pipe_open_failed')
        try:
            mode=w.DWORD(1);self.need(self.k.SetNamedPipeHandleState(h,c.byref(mode),None,None),'cannot_bound_pipe_mode')
            return h
        except BaseException:
            self.k.CloseHandle(h);raise
    def receive(self,h,deadline):
        buf=c.create_string_buffer(MAX);n=w.DWORD();parts=bytearray()
        while time.monotonic()<deadline:
            if self.k.ReadFile(h,buf,MAX,c.byref(n),None):
                if not n.value:raise Refusal('empty_message')
                parts.extend(buf.raw[:n.value]);i=parts.find(b'\n')
                if len(parts)>MAX:raise Refusal('oversize_response')
                if i>=0:
                    if i!=len(parts)-1:raise Refusal('trailing_data')
                    return bytes(parts)
                continue
            err=c.get_last_error()
            if err in BROKEN:return None
            if err not in AGAIN:raise Refusal('read_failed',err)
            time.sleep(.008)
        raise Refusal('read_deadline')
    def send_once(self,h,data,deadline):
        if time.monotonic()>=deadline:raise Refusal('write_deadline')
        if not 0<len(data)<=MAX:raise Refusal('send_size')
        buf=c.create_string_buffer(data);n=w.DWORD()
        self.need(self.k.WriteFile(h,buf,len(data),c.byref(n),None),'write_failed')
        if n.value!=len(data):raise Refusal('incomplete_write')

@dataclass(frozen=True)
class Identity:
    pid:int
    birth:int
    image:str
@dataclass(frozen=True)
class PinnedTarget:
    pipe:str
    process:int
    identity:Identity
    allow_read:bool

def encode(obj):return (json.dumps(obj,sort_keys=True,separators=(',',':'),ensure_ascii=False)+'\n').encode('utf-8')

def legacy_profile(win,target,*,timeout_s=2.0,file_id=None):
    trace=[];h=None;phase='connect';sent=False
    def log(name,**values):trace.append({'event':name,'at_ns':time.monotonic_ns(),**values})
    try:
        if not re.fullmatch(r'\\\\\.\\pipe\\[a-zA-Z0-9-]{1,95}',target.pipe):raise Refusal('invalid_local_host_endpoint')
        deadline=time.monotonic()+timeout_s;log('connect_attempt');h=win.connect_once(target.pipe);log('connected',handle=h);phase='before'
        pre=win.peer(h,target.process,target.identity);log('authenticated_before',handle=h,identity=vars(pre));phase='query'
        method='profile.active';payload={'close_ack':'peer-close-v1'}
        if file_id is not None:
            if not isinstance(file_id,str) or not re.fullmatch(r'[a-z][a-z0-9-]{0,47}',file_id):raise Refusal('invalid_file_id')
            method='profile.scoped_file';payload['file_id']=file_id
        req={'protocol_version':'1','request_id':'req-'+uuid4().hex,'session_id':'target-observer-'+uuid4().hex,'method':method,'payload':payload};q=encode(req);sent=True;log('business_write_attempt',handle=h,wire_hex=q.hex());win.send_once(h,q,deadline);log('business_write_ok',handle=h)
        phase='read';raw=win.receive(h,deadline)
        if raw is None:raise Refusal('peer_disconnected_before_reply')
        log('reply_received',handle=h,wire_hex=raw.hex());phase='after';post=win.peer(h,target.process,target.identity);log('authenticated_after',handle=h,identity=vars(post))
        if pre!=post or time.monotonic()>=deadline:raise Refusal('identity_changed_or_deadline')
        phase='payload'
        try:r=json.loads(raw.decode('utf8','strict'))
        except (UnicodeError,ValueError):raise Refusal('bad_reply') from None
        if type(r)is not dict or set(r)!={'protocol_version','request_id','session_id','ok','result','error','close_ack'} or any(r[x]!=req[x]for x in ('protocol_version','request_id','session_id')) or r['ok'] is not True or r['error'] is not None:raise Refusal('uncorrelated_or_refused_reply')
        p=r['result']
        def valid_profile(row):
            return type(row)is dict and set(row)=={'name','path'} and isinstance(row['name'],str) and 1<=len(row['name'])<=80 and isinstance(row['path'],str) and 1<=len(row['path'])<=512 and PureWindowsPath(row['path']).is_absolute()
        if file_id is None:
            if not valid_profile(p):raise Refusal('invalid_profile_reply')
        else:
            if type(p)is not dict:raise Refusal('invalid_scoped_reply')
            state=p.get('status');keys=set(p)
            if state in ('not_granted','profile_mismatch','unavailable','busy','deadline_exceeded'):
                valid=keys=={'status'}
            elif state=='file_observed':
                valid=keys=={'status','profile','resolved','origins'} and valid_profile(p['profile']) and isinstance(p['resolved'],str) and 1<=len(p['resolved'])<=512 and PureWindowsPath(p['resolved']).is_absolute() and isinstance(p['origins'],list) and 1<=len(p['origins'])<=16 and all(isinstance(o,str)and 1<=len(o)<=96 for o in p['origins'])
            else:valid=False
            if not valid:raise Refusal('invalid_scoped_reply')
        if r['close_ack']!='peer-close-v1':raise Refusal('close_ack_not_negotiated')
        phase='close_ack'
        ack=encode({k:req[k]for k in ('protocol_version','request_id','session_id')}|{'type':'close_ack','close_ack':'peer-close-v1'})
        win.send_once(h,ack,deadline);log('close_ack_sent',handle=h,wire_hex=ack.hex())
        if file_id is not None:return {'state':'verified_read_only_scoped_file','file':p,'trace':trace,'business_attempted':sent}
        return {'state':'verified_read_only_profile','profile':p,'trace':trace,'business_attempted':sent}
    except Refusal as e:
        log('refused',phase=phase,code=e.code,winerror=e.winerror);return {'state':'refused','reason':e.code,'trace':trace,'business_attempted':sent}
    finally:
        if h is not None:
            win.need(win.k.CloseHandle(h),'client_close_failed');log('pipe_closed',handle=h)


def main():
    import sys
    if len(sys.argv)!=2:raise SystemExit(2)
    cfg=json.loads(sys.argv[1]);pid=cfg['pid'];expect=Identity(pid,int(cfg['birth']),cfg['image']);win=Win();op=win.k.OpenProcess;op.argtypes=[w.DWORD,w.BOOL,w.DWORD];op.restype=w.HANDLE
    original=op(0x101000,False,pid)
    if not original:
        print(json.dumps(dict(state='refused',reason='pinned_process_unavailable',trace=[],business_attempted=False)));return
    try:result=legacy_profile(win,PinnedTarget(cfg['pipe'],original,expect,True),file_id=cfg.get("file_id"))
    finally:win.need(win.k.CloseHandle(original),'retained_process_close_failed')
    result['retained_process_closed']=True;print(json.dumps(result,ensure_ascii=True,separators=(',',':')))

if __name__=='__main__':main()
