// Called by the shell before any Wasm or game bundle fetch. Normal links
// start immediately. ?local opens the resource picker before starting.
function setupDragonResources(assetStore, startGame) {
  const dialog = document.getElementById('resources');
  const control = id => document.getElementById('asset-' + id);
  const message = control('status');
  const progress = control('progress');
  const launcher = new URL('dragon-sw.js', location.href).href;
  let busy = false, operation, beforeLaunch = new URLSearchParams(location.search).has('local');

  function showProgress(bytes,total) {
    progress.value = total ? bytes / total : 0;
    control('count').textContent = (bytes/1048576).toFixed(1) + ' / ' + (total/1048576).toFixed(1) + ' MiB';
  }

  function buttons(working) {
    busy = working;
    for (const button of dialog.querySelectorAll('button')) button.disabled = working;
  }

  async function refresh() {
    try {
      const store = await assetStore;
      const {bytes,total,available} = await store.status();
      showProgress(bytes,total);
      message.textContent = available ? '' : '浏览器未启用缓存，可临时使用 ZIP。';
      if (navigator.serviceWorker?.controller?.scriptURL === launcher && bytes === total)
        message.textContent = '已安装，可离线游玩。';
      control('disconnect').hidden = !store.usingZip;
      if (store.usingZip) message.textContent = '本次游戏正直接读取本地 ZIP。';
      control('all').disabled = !available;
      control('clear').disabled = !available || !bytes;
    } catch (_) { message.textContent = '无法读取资源缓存。'; }
  }

  async function showResources() {
    if (!beforeLaunch) Module.ccall('web_clear_keys',null,[],[]);
    control('close').textContent = beforeLaunch ? '进入游戏' : '返回游戏';
    dialog.showModal();
    message.textContent = '正在检查本地资源…';
    await refresh();
  }

  async function saveLauncher() {
    const reg = await navigator.serviceWorker.register(launcher);
    const worker = [reg.installing, reg.waiting, reg.active].find(w => w?.scriptURL === launcher);
    if (!worker) throw new Error('离线启动程序版本不匹配。');
    return new Promise((resolve,reject) => {
      const timer = setTimeout(() => {
        worker.removeEventListener('statechange',check);
        reject(new Error('保存超时'));
      },30000);
      const check = () => {
        const waiting = worker.state === 'installed' && !!reg.active;
        if (!waiting && !['activated','redundant'].includes(worker.state)) return;
        clearTimeout(timer);
        worker.removeEventListener('statechange',check);
        if (worker.state==='redundant') reject(new Error('保存失败'));
        else resolve(waiting);
      };
      worker.addEventListener('statechange',check);
      check();
    });
  }

  async function manage(action,file) {
    if (busy) return;
    buttons(true);
    const pause = control('pause');
    if (action==='direct') message.textContent = '正在检查资源包索引…';
    else if (action==='disconnect') message.textContent = '正在切换资源…';
    else if (action==='clear') message.textContent = '正在清除资源…';
    else {
      operation = new AbortController();
      pause.hidden = pause.disabled = false;
      pause.textContent = file ? '取消导入' : '暂停下载';
      message.textContent = file ? '正在校验本地资源…' : '正在校验已有资源并下载缺少的部分…';
    }
    let result, installed = false;
    try {
      const store = await assetStore;
      if (action==='direct' || action==='disconnect') {
        await store.useZip(file);
      } else if (action==='clear') {
        await store.clear();
        result = '已清除资源，存档和原始 ZIP 均已保留。';
      } else {
        installed = await store.install(file, showProgress, operation.signal);
        if (!installed) result = '本次使用本机 ZIP，下次请重新选择。';
      }
      Module.resetArtworkRetries?.();
      if (action==='direct') {
        buttons(false);
        dialog.close();
        return;
      }
      if (installed) {
        pause.hidden = true;
        message.textContent = '正在保存离线启动程序…';
        try {
          const waiting = await saveLauncher();
          result = waiting ? '资源已就绪。请关闭所有游戏标签页，再打开以启用新版离线启动程序。' :
                             '资源已就绪。保留本站数据即可离线游玩。';
        } catch (_) {
          result = '资源已缓存，下次打开游戏仍需联网。';
        }
      }
    } catch (error) {
      Module.offerReload?.(error);
      result = error.message || '无法安装资源。';
    }
    operation = null;
    pause.hidden = true;
    buttons(false);
    await refresh();
    if (result) message.textContent = result;
    control('close').focus();
  }

  document.getElementById('assets').onclick = showResources;
  control('all').onclick = () => manage('download');
  let selection;
  for (const id of ['direct','local']) control(id).onclick = () => {
    selection = id === 'direct' ? 'direct' : 'import';
    control('file').click();
  };
  control('disconnect').onclick = () => manage('disconnect',null);
  control('file').onchange = event => {
    const file = event.target.files[0];
    event.target.value = '';
    if (file) return manage(selection,file);
  };
  control('clear').onclick = () => manage('clear');
  control('pause').onclick = () => {
    operation?.abort();
    control('pause').disabled = true;
    message.textContent = '正在等待当前资源完成…';
  };
  control('close').onclick = () => dialog.close();
  dialog.oncancel = event => { suppressedKeyUps.add('Escape'); if (busy) event.preventDefault(); };
  dialog.onclose = () => {
    if (beforeLaunch) { beforeLaunch = false; startGame(); }
    else Module.canvas.focus();
  };
  if (beforeLaunch) showResources();
  else startGame();
}
