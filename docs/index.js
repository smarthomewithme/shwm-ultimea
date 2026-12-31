"use strict";
const $=id=>document.getElementById(id);
function choose(id){for(const x of ["ble","esp"]){$(x).setAttribute("aria-pressed",String(x===id));$(x+"-panel").hidden=x!==id;}}
$("ble").addEventListener("click",()=>choose("ble"));$("esp").addEventListener("click",()=>choose("esp"));
fetch("release.json",{cache:"no-store"}).then(r=>{if(!r.ok)throw Error();return r.json();}).then(r=>{
 if(r.public===true&&/^\d+\.\d+\.\d+$/.test(r.version)&&/^[a-f0-9]{64}$/.test(r.sha256)){ $("release-status").textContent="Available: version "+r.version+" • ESP32 DevKit/WROOM-32";$("release-status").classList.add("ok");$("flash").hidden=false;}
 else $("release-status").textContent="Development preview: public firmware will be enabled after physical validation. Source and local test setup are available.";
}).catch(()=>{$("release-status").textContent="Release information unavailable. Try again later."});
