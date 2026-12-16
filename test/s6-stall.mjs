/* Finite backstop for a failed supervisor test. The worker never services
   a message or a timer while blocked. */
import { parentPort, workerData } from 'node:worker_threads';

if (workerData.afterGrant) {
  const go = new Promise(resolve => parentPort.once('message', resolve));
  parentPort.postMessage({ready:true, p:0, w:20002});
  if (await go !== 'run') throw Error('missing permission');
}
Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, 8000);
