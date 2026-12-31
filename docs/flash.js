const $=id=>document.getElementById(id);
function fail(s){$("status").textContent=s;$("install").hidden=true;}
const valid=r=>r&&/^\d+\.\d+\.\d+$/.test(r.version)&&/^[a-f0-9]{64}$/.test(r.sha256);
const digest=async data=>Array.from(new Uint8Array(await crypto.subtle.digest("SHA-256",data)),b=>b.toString(16).padStart(2,"0")).join("");
let urls=[];
async function enable(data,r){
 $("install").hidden=true;
 if(await digest(data)!==r.sha256)throw Error("Firmware checksum did not match. Do not install.");
 for(const u of urls)URL.revokeObjectURL(u);urls=[];
 const firmware=URL.createObjectURL(new Blob([data],{type:"application/octet-stream"}));urls.push(firmware);
 const manifest=URL.createObjectURL(new Blob([JSON.stringify({name:"SHWM ULTIMEA local controller",version:r.version,new_install_prompt_erase:true,new_install_improv_wait_time:0,builds:[{chipFamily:"ESP32",parts:[{path:firmware,offset:0}]}]})],{type:"application/json"}));urls.push(manifest);
 await import("https://unpkg.com/esp-web-tools@10.4.0/dist/web/install-button.js?module");
 $("install").manifest=manifest;$("install").hidden=false;
 $("status").textContent="Firmware "+r.version+" verified. Select your spare ESP32.";
 $("status").classList.add("ok");
}
try{
 const r=await fetch("release.json",{cache:"no-store"}).then(x=>{if(!x.ok)throw Error("Release information unavailable.");return x.json();});
 if(!valid(r))throw Error("Invalid release metadata.");
 if(r.public===true){
  const path="firmware/"+r.version+"/firmware.factory.bin";
  const data=await fetch(path,{cache:"no-store"}).then(x=>{if(!x.ok)throw Error("Firmware unavailable.");return x.arrayBuffer();});
  await enable(data,r);
 }else if(new URLSearchParams(location.search).get("test")==="1"){
  $("status").textContent="Private development test: select the local candidate bundle.";
  $("local-test").hidden=false;
  $("candidate").addEventListener("change",async()=>{
   const input=$("candidate"),file=input.files?.[0];input.value="";$("install").hidden=true;$("status").classList.remove("ok");if(!file)return;
   input.disabled=true;
   try{
    if(file.size>5650000)throw Error("Bundle too large.");
    const bundle=JSON.parse(await file.text());
    if(bundle.format!=="shwm-firmware-bundle-v1"||typeof bundle.release_json!=="string"||typeof bundle.image_b64!=="string")throw Error("Invalid firmware bundle.");
    const release=JSON.parse(bundle.release_json);
    if(release.project!=="ultimea-local"||release.role!=="reader"||release.board!=="esp32dev"||release.synthetic!==false||release.version!==r.version||release.image_sha256!==r.sha256)throw Error("Not the exact SHWM candidate.");
    const data=Uint8Array.from(atob(bundle.image_b64),c=>c.charCodeAt(0));
    if(data.length!==release.bytes)throw Error("Incorrect firmware size.");
    await enable(data,r);
   }catch(e){fail(e instanceof Error?e.message:"Candidate rejected.");}finally{input.disabled=false;}
  });
 }else throw Error("Public firmware is not enabled yet.");
}catch(e){fail(e instanceof Error?e.message:"Installer unavailable.");}
