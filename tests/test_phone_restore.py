"""The phone page's memory restore, run in node against a model of the radio."""

import re
import shutil
import subprocess
import unittest
from pathlib import Path

PAGE = Path(__file__).resolve().parent.parent / "hardware/xiao-kiss/main/index.html"

MODEL = r"""
const assert=require("assert");
const WHY={remote_off:"off"}, wait=async()=>{};
let mems=[], cells, sent, reads, onWrite, onRead, edit;
const etag=n=>cells[n].etag;
/* The part of the XIAO's API the restore uses. onWrite says how a write ends. */
const api=async q=>{
  const [cmd,n,tag,hz]=q.split(" ");
  if(cmd==="status") return {ok:1,edit};
  if(cmd==="channel"){ reads.push(+n); const e=onRead?.(+n); if(e) return {ok:0,error:e}; return {ok:1,channel:+n,etag:etag(n),hz:cells[n].hz,name:"",memory:"",empty:0}; }
  assert.equal(cmd,"write"); sent.push([+n,tag]);
  if(tag!==etag(n)) return {ok:0,error:"changed"};
  const state=onWrite(+n)||"applied"; if(state==="applied") cells[n]={etag:"new"+n,hz:+hz};
  edit={channel:+n,state}; return {ok:1};
};
"""

CASES = r"""
const item=n=>({m:{channel:n,hz:145000000+n,mode:"fm",duplex:"off",offset_hz:0,tone:"off",memory:"",skip:"off",name:""},is:{etag:"old"+n}});
function start(n){ cells={}; for(let i=1;i<=n;i++) cells[i]={etag:"old"+i,hz:1}; sent=[]; reads=[]; onWrite=()=>{}; onRead=null; edit=undefined; return Object.keys(cells).map(n=>item(+n)); }
const ends=l=>l.map(x=>x.end).join(), run=(l,stop=()=>false)=>restoreAll(l,stop,()=>{});
(async()=>{
  let l=start(3), first=true;
  assert.equal(await run(l),3); assert.equal(ends(l),"applied,applied,applied"); assert.equal(sent.length,3);

  // A place that only comes free later: refused once, written on pass two, with the reviewed etag.
  l=start(2); onWrite=n=>n===1&&first?(first=false,"refused"):0;
  assert.equal(await run(l),2); assert.deepEqual(sent,[[1,"old1"],[2,"old2"],[1,"old1"]]);

  // Busy or refused, then edited at the radio before pass two: the edit stays.
  for(const why of ["busy","refused"]){
    l=start(2); onWrite=n=>{ if(n===1) return why; cells[1]={etag:"edited",hz:7}; };
    assert.equal(await run(l),1); assert.equal(ends(l),"changed,applied"); assert.equal(cells[1].hz,7);
    assert.deepEqual(sent,[[1,"old1"],[2,"old2"]]); assert.equal(l[0].is.etag,"old1");
  }

  // Edited between the read and the write: the etag stops it, and it is not tried again.
  l=start(2); { let armed=true; onRead=n=>{ if(n===1&&armed){ armed=false; queueMicrotask(()=>{ cells[1]={etag:"edited",hz:7}; }); } };
    const got=await run(l); assert(got===1); assert.equal(ends(l),"changed,applied"); assert.equal(cells[1].hz,7); }

  // May have been written: once only, and the list shows what the radio holds.
  l=start(2); mems=[]; onWrite=n=>n===1?(cells[1].hz=9,"unverified"):0;
  assert.equal(await run(l),1); assert.equal(ends(l),"unverified,applied"); assert.equal(sent.length,2); assert.equal(mems.find(x=>x.channel===1).hz,9);

  // What pass one found out survives pass two; refused twice ends it.
  l=start(4); cells[1].etag="edited"; onWrite=n=>n===2?"refused":n===3?"unverified":0;
  assert.equal(await run(l),1); assert.equal(ends(l),"changed,refused,unverified,applied"); assert.equal(sent.filter(x=>x[0]===2).length,2); assert.equal(sent.filter(x=>x[0]===3).length,1);

  // Remote control off, no answer or no read ends it: the rest is listed as not reached.
  for(const why of ["remote_off","no_answer"]){ l=start(3); onWrite=n=>n===2?why:0; assert.equal(await run(l),1); assert.equal(ends(l),`applied,${why},`); assert.equal(sent.length,2); }
  l=start(3); onRead=n=>n===2?"remote_off":0; assert.equal(await run(l),1); assert.equal(ends(l),"applied,unread,"); assert.equal(sent.length,1);

  // Stopped during pass two: earlier results stay.
  l=start(3); onWrite=()=>"refused"; assert.equal(await run(l,()=>sent.length>=4),0); assert.equal(ends(l),"refused,refused,refused"); assert.equal(sent.length,4);
  for(const x of l) assert(FAILED[x.end]); for(const k of ["changed","unread",undefined]) assert(RSLEFT[k]); assert(FAILED.unverified);
})().catch(e=>{ console.error(e); process.exit(1); });
"""


@unittest.skipUnless(shutil.which("node"), "needs node")
class RestoreTests(unittest.TestCase):
    def piece(self, start: str, end: str) -> str:
        page = PAGE.read_text(encoding="utf-8")
        self.assertEqual(page.count(start), 1, start)
        at = page.index(start)
        return page[at : page.index(end, at) + len(end)]

    def test_restore(self):
        code = MODEL + "".join(
            [
                self.piece("async function readMemory(n){", "\n}\n"),
                self.piece("const FAILED={", "\n"),
                self.piece("const words=", "\n"),
                self.piece("async function sendEdit(n,q){", "\n}\n"),
                self.piece("function relist(n,m){", "\n"),
                self.piece("async function reread(n){", "\n"),
                self.piece("async function restoreAll(", "\n}\n"),
                self.piece("const RSLEFT={", "\n"),
            ]
        ) + CASES
        run = subprocess.run(["node", "-"], input=code, capture_output=True, text=True, timeout=60)
        self.assertEqual(run.returncode, 0, run.stderr)

    def test_page_script_parses(self):
        page = PAGE.read_text(encoding="utf-8")
        for script in re.findall(r"<script>(.*?)</script>", page, re.S):
            run = subprocess.run(["node", "--check", "-"], input=script, capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stderr)


if __name__ == "__main__":
    unittest.main()
