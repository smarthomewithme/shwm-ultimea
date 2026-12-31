"use strict";
const $=id=>document.getElementById(id);
const random=n=>crypto.getRandomValues(new Uint8Array(n));
const toBase64=bytes=>btoa(String.fromCharCode(...bytes));
const toHex=bytes=>Array.from(bytes,b=>b.toString(16).padStart(2,"0")).join("");
function generate(){
 if(!window.isSecureContext||!crypto.getRandomValues)throw Error("Open this generator over HTTPS.");
 $("api").value=toBase64(random(32));
 $("ota").value=toHex(random(24));
 $("copy-api").disabled=false;$("copy-ota").disabled=false;$("copy-yaml").disabled=false;
 $("yaml").hidden=true;$("yaml").value="";
 $("status").textContent="Keys generated privately in your browser. Save them before leaving this page.";
}
function yaml(){return 'ultimea_dev_api_key: "'+$("api").value+'"\nultimea_dev_ota_password: "'+$("ota").value+'"';}
async function copy(value,field){
 if(!value)return;
 try{await navigator.clipboard.writeText(value);$("status").textContent="Copied. Keep this credential private.";}
 catch(_){if(field.id==="yaml"){field.hidden=false;field.value=value;}field.focus();field.select();$("status").textContent="Text selected. Press Ctrl+C (Windows) or Command+C (Mac) to copy.";}
}
$("generate").addEventListener("click",()=>{try{generate();}catch(e){$("status").textContent=e.message;}});
$("copy-api").addEventListener("click",()=>copy($("api").value,$("api")));
$("copy-ota").addEventListener("click",()=>copy($("ota").value,$("ota")));
$("copy-yaml").addEventListener("click",()=>copy(yaml(),$("yaml")));
