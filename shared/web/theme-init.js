/* theme-init.js — 在首屏绘制前应用主题偏好，避免闪烁（同步加载，必须放在样式表之前） */
(function () {
  var pref = 'auto';
  try { pref = localStorage.getItem('veglia-theme') || 'auto'; } catch (e) {}
  var sys = window.matchMedia && matchMedia('(prefers-color-scheme: dark)').matches ? 'dark' : 'light';
  document.documentElement.dataset.themePref = pref;
  document.documentElement.dataset.theme = pref === 'auto' ? sys : pref;
})();
