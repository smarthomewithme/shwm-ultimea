const $=id=>document.getElementById(id);
try{
 const r=await fetch("release.json",{cache:"no-store"}).then(x=>{if(!x.ok)throw Error("Release information unavailable.");return x.json();});
 if(r.public!==true||!/^\d+\.\d+\.\d+$/.test(r.version)||!/^[a-f0-9]{64}$/.test(r.sha256))throw Error("Public firmware is not enabled yet.");
 const path="firmware/"+r.version+"/firmware.factory.bin";
 const data=await fetch(path,{cache:"no-store"}).then(x=>{if(!x.ok)throw Error("Firmware unavailable.");return x.arrayBuffer();});
 const digest=Array.from(new Uint8Array(await crypto.subtle.digest("SHA-256",data)),b=>b.toString(16).padStart(2,"0")).join("");
 if(digest!==r.sha256)throw Error("Firmware checksum did not match. Do not install.");
 const firmware=URL.createObjectURL(new Blob([data],{type:"application/octet-stream"}));
 const manifest=URL.createObjectURL(new Blob([JSON.stringify({name:"SHWM ULTIMEA local controller",version:r.version,new_install_prompt_erase:true,new_install_improv_wait_time:0,builds:[{chipFamily:"ESP32",parts:[{path:firmware,offset:0}]}]})],{type:"application/json"}));
 await import("https://unpkg.com/esp-web-tools@10.4.0/dist/web/install-button.js?module");
 $("install").manifest=manifest;$("install").hidden=false;
 $("status").textContent="Firmware "+r.version+" verified. Select your spare ESP32.";
 $("status").classList.add("ok");
}catch(e){$("status").textContent=e instanceof Error?e.message:"Installer unavailable.";}
