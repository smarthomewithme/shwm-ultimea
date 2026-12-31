import {fetchRelease,prepareInstall} from "./firmware-loader.js";
const $=id=>document.getElementById(id);
let loading=null,done=false;
async function prepare(){
 if(done||loading)return;
 loading=(async()=>{try{
 $("release-status").textContent="Preparing firmware…";
 const r=await fetchRelease();
 await prepareInstall($("install"),r);
 $("release-status").textContent="Version "+r.version+" • ESP32 DevKit/WROOM-32 • firmware verified.";
 $("release-status").classList.add("ok");done=true;
 }catch(e){$("release-status").textContent="Unable to prepare embedded installation. Open the installer in a separate tab.";}})();
 await loading;loading=null;
}
function choose(id){for(const x of ["ble","esp"]){$(x).setAttribute("aria-pressed",String(x===id));$(x+"-panel").hidden=x!==id;}if(id==="esp")prepare();}
$("ble").addEventListener("click",()=>choose("ble"));$("esp").addEventListener("click",()=>choose("esp"));
choose(new URLSearchParams(location.search).get("method")==="esp"?"esp":"ble");
