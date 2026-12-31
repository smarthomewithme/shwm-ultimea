import {fetchRelease,prepareInstall} from "./firmware-loader.js";
const $=id=>document.getElementById(id);
try{const r=await fetchRelease();await prepareInstall($("install"),r);$("status").textContent="Version "+r.version+" verified. Select your spare ESP32.";$("status").classList.add("ok");}catch(e){$("status").textContent=e instanceof Error?e.message:"Installer unavailable.";}
