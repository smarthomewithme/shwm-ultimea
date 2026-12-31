export function validRelease(r){return !!r&&r.public===true&&/^\d+\.\d+\.\d+$/.test(r.version)&&/^[a-f0-9]{64}$/.test(r.sha256);}
export async function fetchRelease(){const r=await fetch("release.json",{cache:"no-store"});if(!r.ok)throw Error("Release information unavailable.");const data=await r.json();if(!validRelease(data))throw Error("Firmware is currently unavailable.");return data;}
export async function prepareInstall(element,r){
 if(!validRelease(r))throw Error("Invalid release metadata.");
 const file=new URL("firmware/"+r.version+"/firmware.factory.bin",location.href);
 const response=await fetch(file,{cache:"no-store"});if(!response.ok)throw Error("Firmware unavailable.");
 const data=await response.arrayBuffer();
 const digest=Array.from(new Uint8Array(await crypto.subtle.digest("SHA-256",data)),b=>b.toString(16).padStart(2,"0")).join("");
 if(digest!==r.sha256)throw Error("Firmware checksum did not match. Do not install.");
 const firmware=URL.createObjectURL(new Blob([data],{type:"application/octet-stream"}));
 const manifest=URL.createObjectURL(new Blob([JSON.stringify({name:"SHWM ULTIMEA local controller",version:r.version,new_install_prompt_erase:true,new_install_improv_wait_time:0,builds:[{chipFamily:"ESP32",parts:[{path:firmware,offset:0}]}]})],{type:"application/json"}));
 try{await import("https://unpkg.com/esp-web-tools@10.4.0/dist/web/install-button.js?module");await customElements.whenDefined("esp-web-install-button");element.manifest=manifest;element.hidden=false;}catch(e){URL.revokeObjectURL(firmware);URL.revokeObjectURL(manifest);throw e;}
}
