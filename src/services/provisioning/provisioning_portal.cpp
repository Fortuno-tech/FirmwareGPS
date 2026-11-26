#include "services/provisioning/provisioning_portal.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <WiFi.h>

#include <cstring>
#include <memory>

#ifdef ESP32_TARGET
#include <mbedtls/md.h>
#endif

#include "config/provisioning_config.h"
#include "constants/version.h"
#include "services/mqtt/mqtt_identity.h"
#include "types/mqtt_types.h"

namespace fortico {
namespace services {
namespace {

constexpr uint8_t kNoClient = 0xFFU;
constexpr std::size_t kMaxMessageLength = 8192U;
constexpr std::size_t kMaxCertificateBase64Size = 3072U;
constexpr uint8_t kMaxAuthenticationAttempts = 5U;
constexpr uint32_t kSessionTimeoutMs = 45U * 60U * 1000U;

const char kDefaultHiveMqCertBase64[] PROGMEM =
    "LS0tLS1CRUdJTiBDRVJUSUZJQ0FURS0tLS0tCk1JSUZhekNDQTFPZ0F3SUJBZ0lSQUlJUXo3RFNRT05aUkdQZ3UyT0Npd0F3RFFZSktvWklodmNOQVFFTEJRQXcK"
    "VHpFTE1Ba0dBMVVFQmhNQ1ZWTXhLVEFuQmdOVkJBb1RJRWx1ZEdWeWJtVjBJRk5sWTNWeWFYUjVJRkpsYzJWaApjbU5vSUVkeWIzVndNUlV3RXdZRFZRUURFd3hK"
    "VTFKSElGSnZiM1FnV0RFd0hoY05NVFV3TmpBME1URXdORE00CldoY05NelV3TmpBME1URXdORE00V2pCUE1Rc3dDUVlEVlFRR0V3SlZVekVwTUNjR0ExVUVDaE1n"
    "U1c1MFpYSnUKWlhRZ1UyVmpkWEpwZEhrZ1VtVnpaV0Z5WTJnZ1IzSnZkWEF4RlRBVEJnTlZCQU1UREVsVFVrY2dVbTl2ZENCWQpNVENDQWlJd0RRWUpLb1pJaHZj"
    "TkFRRUJCUUFEZ2dJUEFEQ0NBZ29DZ2dJQkFLM29KSFAwRkRmem01NHJWeWdjCmg3N2N0OTg0a0l4dVBPWlhvSGozZGNLaS92VnFidllBVHlqYjNtaUdiRVNUdHJG"
    "ai9SUVNhNzhmMHVveG15RisKMFRNOHVrajEzWG5mczdqL0V2RWhta3ZCaW9aeGFVcG1abXlQZmp4d3Y2MHBJZ2J6NU1EbWdLN2lTNCszbVg2VQpBNS9UUjVkOG1V"
    "Z2pVK2c0cms4S2I0TXUwVWxYaklCMHR0b3YwRGlOZXdOd0lSdDE4akE4K28rdTNkcGpxK3NXClQ4S09FVXQrend2by83VjNMdlN5ZTByZ1RCSWxESENOQXltZzRW"
    "TWs3QlBaN2htL0VMTktqRCtKbzJGUjNxeUgKQjVUMFkzSHNMdUp2VzVpQjRZbGNOSGxzZHU4N2tHSjU1dHVrbWk4bXhkQVE0UTdlMlJDT0Z2dTM5NmozeCtVQwpC"
    "NWlQTmdpVjUrSTNsZzAyZFo3N0RuS3hIWnU4QS9sSkJkaUIzUVcwS3RaQjZhd0JkcFVLRDlqZjFiMFNIelV2CktCZHMwcGpCcUFsa2QyNUhON3JPckZsZWFKMS9j"
    "dGFKeFFaQktUNVpQdDBtOVNUSkVhZGFvMHhBSDBhaG1iV24KT2xGdWhqdWVmWEtuRWdWNFdlMCtVWGdWQ3dPUGpkQXZCYkkrZTBvY1MzTUZFdnpHNnVCUUUzeERr"
    "M1N6eW5UbgpqaDhCQ05BdzFGdHhOclFIdXNFd01GeEl0NEk3bUtaOVlJcWlveW1DekxxOWd3UWJvb01EUWFIV0JmRWJ3cmJ3CnFIeUdPMGFvU0NxSTNIYWFkcjhm"
    "YXFVOUdZL3JPUE5rM3NnckRRb28vL2ZiNGhWQzFDTFFKMTNoZWY0WTUzQ0kKclU3bTJZczZ4dDBuVVc3L3ZHVDFNME5QQWdNQkFBR2pRakJBTUE0R0ExVWREd0VC"
    "L3dRRUF3SUJCakFQQmdOVgpIUk1CQWY4RUJUQURBUUgvTUIwR0ExVWREZ1FXQkJSNXRGbm1lN2JsNUFGemdBaUl5QnBZOXVtYmJqQU5CZ2txCmhraUc5dzBCQVFz"
    "RkFBT0NBZ0VBVlI5WXFieXlxRkRRRExIWUdta2dKeWtJckdGMVhJcHUrSUxsYVMvVjlsWkwKdWJoekVGblRJWmQrNTB4eCs3TFNZSzA1cUF2cUZ5RldoZkZRRGxu"
    "cnp1Qlo2YnJKRmUrR25ZK0VnUGJrNlpHUQozQmViWWh0RjhHYVYwbnh2d3VvNzd4L1B5OWF1Si9HcHNNaXUvWDErbXZvaUJPdi8yWC9xa1NzaXNSY09qL0tLCk5G"
    "dFkyUHdCeVZTNXVDYk1pb2d6aVV3dGhEeUMzKzZXVndXNkxMdjN4TGZIVGp1Q3ZqSElJbk56a3RIQ2dLUTUKT1JBekk0Sk1QSitHc2xXWUhiNHBob3dpbTU3aWF6"
    "dFhPb0p3VGR3Sng0bkxDZ2ROYk9oZGpzbnZ6cXZIdTdVcgpUa1hXU3RBbXpPVnl5Z2hxcFpYakZhSDNwTzNKTEYrbCsvK3NLQUl1dnRkN3UrTnhlNUFXMHdkZVJs"
    "TjhOd2RDCmpOUEVscHpWbWJVcTRKVWFnRWl1VERrSHpzeEhwRktWSzdxNCs2M1NNMU45NVIxTmJkV2hzY2RDYitaQUp6VmMKb3lpM0I0M25qVE9RNXlPZisxQ2Nl"
    "V3hHMWJRVnM1WnVmcHNNbGpxNFVpMC8xbHZoK3dqQ2hQNGtxS09KMnF4cQo0Umdxc2FoRFlWdlRIOXc3alhieUxlaU5kZDhYTTJ3OVUvdDd5MEZmLzl5aTBHRTQ0"
    "WmE0ckYyTE45ZDExVFBBCm1SR3VuVUhCY25XRXZnSkJRbDluSkVpVTBac252Z2MvdWJoUGdYUlI0WHEzN1owajRyN2cxU2dFRXp3eEE1N2QKZW15UHhnY1l4bi9l"
    "UjQ0L0tKNEVCcytsVkRSM3ZleUptK2tYUTk5YjIxLytqaDVYb3MxQW5YNWlJdHJlR0NjPQotLS0tLUVORCBDRVJUSUZJQ0FURS0tLS0tCg==";

const char kSetupPage[] PROGMEM = R"HTML(
<!DOCTYPE html>
<html lang="fr">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#f4f6fa">
<title>Configuration du boîtier IoT</title>
<style>
:root{color-scheme:light;font-family:"Outfit",Inter,-apple-system,BlinkMacSystemFont,"Segoe UI",sans-serif;color:#0f172a;background:#f4f6fa;font-synthesis:none;text-rendering:optimizeLegibility;-webkit-font-smoothing:antialiased;--primary:#0ea5e9;--primary-dark:#0284c7;--border:#e2e8f0;--muted:#64748b;--surface:#fff}
*{box-sizing:border-box}
body{min-width:320px;min-height:100vh;margin:0;padding:48px 24px;background:#f4f6fa}
main{width:min(100%,920px);margin:0 auto}
.page-header{margin-bottom:24px}
.eyebrow{margin:0 0 8px;color:var(--primary-dark);font-size:13px;font-weight:650;letter-spacing:.06em;text-transform:uppercase}
h1{margin:0;font-size:clamp(26px,4vw,34px);font-weight:650;letter-spacing:-.035em;line-height:1.2}
.page-description{max-width:640px;margin:10px 0 0;color:var(--muted);font-size:15px;line-height:1.55}
.status-bar{margin-bottom:18px;padding:14px 18px;border:1px solid var(--border);border-radius:12px;background:var(--surface);box-shadow:0 1px 3px rgb(15 23 42 / 4%)}
#status{margin:0;font-size:14px;font-weight:560;color:#1e293b}
.form-sections{display:grid;gap:18px}
.section-card{padding:24px;border:1px solid var(--border);border-radius:16px;background:var(--surface);box-shadow:0 1px 3px rgb(15 23 42 / 4%)}
.section-heading{display:flex;align-items:flex-start;gap:14px;margin-bottom:24px}
.section-icon{display:grid;width:42px;height:42px;flex:0 0 42px;place-items:center;border-radius:12px;background:#e0f2fe;color:var(--primary-dark)}
.section-icon svg{width:21px;height:21px}
h2{margin:0;font-size:18px;font-weight:620;line-height:1.4}
.section-description{margin:4px 0 0;color:var(--muted);font-size:13px;line-height:1.45}
.fields{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:18px 16px}
.fields.credentials{grid-template-columns:repeat(2,minmax(0,1fr))}
.field{min-width:0}.field.full{grid-column:1 / -1}
label{display:block;margin-bottom:7px;color:#334155;font-size:13px;font-weight:560}
.input-wrap{position:relative}
.input-icon{position:absolute;top:50%;left:13px;width:18px;height:18px;color:#64748b;pointer-events:none;transform:translateY(-50%)}
input{width:100%;min-height:48px;padding:11px 13px 11px 41px;border:1px solid #cbd5e1;border-radius:10px;outline:none;background:var(--surface);color:#0f172a;font:inherit;font-size:14px;transition:border-color 140ms ease,box-shadow 140ms ease}
input[type="file"]{padding:11px 13px}
input::placeholder{color:#94a3b8;opacity:1}
input:hover{border-color:#94a3b8}
input:focus{border-color:var(--primary);box-shadow:0 0 0 3px rgb(14 165 233 / 18%)}
.form-footer{display:flex;align-items:center;justify-content:space-between;gap:16px;margin-top:20px;padding:16px 18px;border:1px solid #bfdbfe;border-radius:12px;background:#eff6ff}
.form-note{margin:0;color:#475569;font-size:13px;line-height:1.5}
button{min-height:44px;flex:0 0 auto;padding:0 18px;border:0;border-radius:10px;background:var(--primary);color:#fff;font:inherit;font-size:14px;font-weight:600;cursor:pointer}
button:hover:not(:disabled){background:var(--primary-dark)}
button:disabled{cursor:not-allowed;opacity:.55}
[hidden]{display:none !important}
@media(max-width:700px){body{padding:28px 16px}.fields,.fields.credentials{grid-template-columns:1fr}.section-card{padding:20px}.form-footer{align-items:stretch;flex-direction:column}}
</style>
</head>
<body>
<main>
<header class="page-header">
<p class="eyebrow">Gestion de la flotte</p>
<h1>Configuration d’un boîtier IoT</h1>
<p class="page-description">Renseignez les informations du boîtier et ses identifiants de connexion au broker MQTT.</p>
</header>
<div class="status-bar"><p id="status">Connexion au boîtier…</p></div>
<form id="setup" autocomplete="off">
<section id="login" class="section-card" hidden>
<div class="section-heading">
<span class="section-icon" aria-hidden="true"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><rect x="4" y="10" width="16" height="11" rx="2"/><path d="M8 10V7a4 4 0 0 1 8 0v3m-4 5v2"/></svg></span>
<div><h2>Ouverture de session</h2><p class="section-description">Utilisez le mot de passe privé du point d’accès Wi-Fi de configuration.</p></div>
</div>
<div class="field">
<label for="sessionPassword">Mot de passe temporaire de session</label>
<div class="input-wrap"><svg class="input-icon" aria-hidden="true" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><rect x="4" y="10" width="16" height="11" rx="2"/><path d="M8 10V7a4 4 0 0 1 8 0v3m-4 5v2"/></svg>
<input id="sessionPassword" type="password" placeholder="Mot de passe de session" autocomplete="current-password"></div>
</div>
<footer class="form-footer"><p class="form-note">La session reste active pendant 45 minutes d’inactivité.</p><button type="button" id="loginButton">Ouvrir la session</button></footer>
</section>
<div id="configuration" class="form-sections" hidden>
<section class="section-card" aria-labelledby="device-heading">
<div class="section-heading">
<span class="section-icon" aria-hidden="true"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><rect x="4" y="4" width="16" height="16" rx="2"/><path d="M9 9h6v6H9zM9 2v2m6-2v2M9 20v2m6-2v2M2 9h2m-2 6h2m16-6h2m-2 6h2"/></svg></span>
<div><h2 id="device-heading">Boîtier IoT</h2><p class="section-description">Identifiez le boîtier à ajouter à la flotte.</p></div>
</div>
<div class="fields">
<div class="field"><label for="device-serial">Numéro de série</label><div class="input-wrap"><svg class="input-icon" aria-hidden="true" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M4 5h16v14H4zM8 9h8M8 12h8M8 15h4"/></svg><input id="device-serial" name="device_serial" type="text" placeholder="Ex. SN-004821" maxlength="63" autocomplete="off" required></div></div>
<div class="field"><label for="imei">IMEI</label><div class="input-wrap"><svg class="input-icon" aria-hidden="true" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><rect x="6" y="2.5" width="12" height="19" rx="2"/><path d="M10 5h4M10 18.5h4"/></svg><input id="imei" name="imei" type="text" inputmode="numeric" placeholder="Ex. 356938035643809" maxlength="20" autocomplete="off"></div></div>
<div class="field"><label for="firmware">Version firmware</label><div class="input-wrap"><svg class="input-icon" aria-hidden="true" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><rect x="5" y="5" width="14" height="14" rx="2"/><path d="M9 9h6v6H9zM9 2v3m6-3v3M9 19v3m6-3v3M2 9h3m-3 6h3m14-6h3m-3 6h3"/></svg><input id="firmware" name="firmware_version" type="text" placeholder="Ex. 2.4.1" maxlength="50" autocomplete="off"></div></div>
</div>
</section>
<section class="section-card" aria-labelledby="broker-heading">
<div class="section-heading">
<span class="section-icon" aria-hidden="true"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M12 3 4.5 7v5c0 4.5 3.2 7.6 7.5 9 4.3-1.4 7.5-4.5 7.5-9V7L12 3z"/><path d="M9.5 12.2 11.2 14l3.5-3.8"/></svg></span>
<div><h2 id="broker-heading">Accès au broker MQTT</h2><p class="section-description">Identifiants utilisés par le boîtier pour se connecter au broker.</p></div>
</div>
<div class="fields credentials">
<div class="field"><label for="broker-username">Username</label><div class="input-wrap"><svg class="input-icon" aria-hidden="true" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="8" r="4"/><path d="M4 21a8 8 0 0 1 16 0"/></svg><input id="broker-username" name="broker_username" type="text" placeholder="Nom d’utilisateur broker" maxlength="63" autocomplete="off" required></div></div>
<div class="field"><label for="broker-password">Mot de passe</label><div class="input-wrap"><svg class="input-icon" aria-hidden="true" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><rect x="4" y="10" width="16" height="11" rx="2"/><path d="M8 10V7a4 4 0 0 1 8 0v3m-4 5v2"/></svg><input id="broker-password" name="broker_password" type="password" placeholder="Mot de passe broker" maxlength="95" autocomplete="new-password" required></div></div>
<div class="field full"><label for="certificateFile">Certificat CA HiveMQ (.pem) — optionnel (intégré par défaut)</label><input id="certificateFile" type="file" accept=".pem,text/plain"></div>
</div>
</section>
<footer class="form-footer"><p class="form-note">Les clés HMAC et OTA sont injectées et stockées en mémoire NVS côté boîtier.</p><button id="submitButton" type="submit" disabled>Enregistrer la configuration</button></footer>
</div>
</form>
</main>
<script>
(()=>{const status=document.querySelector('#status'),login=document.querySelector('#login'),config=document.querySelector('#configuration'),form=document.querySelector('#setup'),submit=document.querySelector('#submitButton'),certificateFile=document.querySelector('#certificateFile'),loginPwd=document.querySelector('#sessionPassword'),firmwareInput=document.querySelector('#firmware');
let closeReason='';
const socket=new WebSocket(`ws://${location.hostname||'192.168.4.1'}:81/`);
socket.onopen=()=>{status.textContent='Connexion au point d’accès établie.'};
socket.onmessage=event=>{let m;try{m=JSON.parse(event.data)}catch{return}
if(m.type==='auth_required'){login.hidden=false;status.textContent='Authentification temporaire requise.'}
else if(m.type==='authenticated'){login.hidden=true;config.hidden=false;if(m.firmwareVersion){firmwareInput.value=m.firmwareVersion;firmwareInput.readOnly=true}status.textContent='Session ouverte. Saisissez les informations et le certificat CA.';submit.disabled=false}
else if(m.type==='session_expired'){closeReason='expired';status.textContent='Session expirée après 45 min d’inactivité. Rechargez la page pour vous reconnecter.';submit.disabled=true}
else if(m.type==='error'){if(m.code==='AUTH_FAILED'){closeReason='auth_failed';status.textContent='Mot de passe incorrect — connexion refusée. Rechargez la page et réessayez.'}else if(m.code==='CERTIFICATE_INVALID'){status.textContent='Certificat incorrect. Sélectionnez tools/certificates/hivemq-ca.pem.';if(!config.hidden)submit.disabled=false}else{status.textContent=m.reason?`Échec (${m.code}) : ${m.reason}`:'Échec : vérifiez la saisie et réessayez.';if(!config.hidden)submit.disabled=false}}
else if(m.type==='saved'){closeReason='saved';status.textContent='Configuration enregistrée avec succès. Le boîtier redémarre.';window.dispatchEvent(new CustomEvent('fortico:provisioned',{detail:m}));form.reset();submit.disabled=true}};
socket.onclose=event=>{submit.disabled=true;if(closeReason)return;status.textContent=`Connexion perdue (code ${event.code}). Rechargez la page pour vous reconnecter.`};
function sendAuth(){if(socket.readyState!==WebSocket.OPEN||!loginPwd.value)return;socket.send(JSON.stringify({type:'authenticate',password:loginPwd.value}));loginPwd.value='';status.textContent='Authentification…'}
document.querySelector('#loginButton').onclick=sendAuth;
loginPwd.addEventListener('keydown',e=>{if(e.key==='Enter'){e.preventDefault();sendAuth()}});
form.addEventListener('submit',async event=>{event.preventDefault();if(socket.readyState!==WebSocket.OPEN||submit.disabled)return;const file=certificateFile.files[0];submit.disabled=true;status.textContent='Validation et enregistrement…';const data=Object.fromEntries(new FormData(form).entries());if(typeof data.device_serial==='string')data.device_serial=data.device_serial.trim();if(typeof data.broker_username==='string')data.broker_username=data.broker_username.trim();if(file){let pem=(await file.text()).replace(/\r\n?/g,'\n');if(!pem.startsWith('-----BEGIN CERTIFICATE-----')||!pem.trimEnd().endsWith('-----END CERTIFICATE-----')){status.textContent='Le fichier sélectionné ne semble pas être un certificat PEM.';submit.disabled=false;return}const bytes=new TextEncoder().encode(pem);let binary='';for(const byte of bytes)binary+=String.fromCharCode(byte);data.certificateBase64=btoa(binary);pem='';binary=''}socket.send(JSON.stringify(data));for(const input of form.querySelectorAll('input'))if(input.type!=='file')input.value='';certificateFile.value=''});
})();
</script>
</body>
</html>
)HTML";

bool readTextField(JsonDocument& document, const char* fieldName,
                   char* destination, std::size_t capacity,
                   std::size_t minimumLength, std::size_t maximumLength,
                   bool trimSpaces = false)
{
    const JsonVariant value = document[fieldName];
    if (!value.is<const char*>()) {
        return false;
    }
    const JsonString text = value.as<JsonString>();
    if (text.isNull()) {
        return false;
    }
    const char* raw = text.c_str();
    std::size_t start = 0U;
    std::size_t end = text.size();
    if (trimSpaces) {
        while (start < end && (raw[start] == ' ' || raw[start] == '\t')) {
            ++start;
        }
        while (end > start && (raw[end - 1U] == ' ' || raw[end - 1U] == '\t')) {
            --end;
        }
    }
    const std::size_t trimmedLength = end - start;
    if (trimmedLength < minimumLength ||
        trimmedLength > maximumLength || trimmedLength >= capacity) {
        return false;
    }
    for (std::size_t index = start; index < end; ++index) {
        const uint8_t character = static_cast<uint8_t>(raw[index]);
        if (character < 0x20U || character > 0x7EU || character == 0U) {
            return false;
        }
    }
    std::memcpy(destination, raw + start, trimmedLength);
    destination[trimmedLength] = '\0';
    return true;
}

bool isMessageType(JsonDocument& document, const char* expected)
{
    const JsonVariant value = document["type"];
    return value.is<const char*>() &&
        std::strcmp(value.as<const char*>(), expected) == 0;
}

bool isExpectedHiveMqCertificate(const char* base64Data, std::size_t length)
{
    std::unique_ptr<uint8_t[]> certificate(new uint8_t[2048]{});
    std::size_t certificateLength = 2048U;
    if (!ProvisioningService::base64Decode(
            base64Data, length, certificate.get(), certificateLength) ||
        certificateLength != ProvisioningService::ExpectedHiveMqCertSize) {
        std::memset(certificate.get(), 0, 2048U);
        return false;
    }

#ifdef ESP32_TARGET
    constexpr uint8_t expectedDigest[32] = {
        0x22U, 0xB5U, 0x57U, 0xA2U, 0x70U, 0x55U, 0xB3U, 0x36U,
        0x06U, 0xB6U, 0x55U, 0x9FU, 0x37U, 0x70U, 0x39U, 0x28U,
        0xD3U, 0xE4U, 0xADU, 0x79U, 0xF1U, 0x10U, 0xB4U, 0x07U,
        0xD0U, 0x49U, 0x86U, 0xE1U, 0x84U, 0x35U, 0x43U, 0xD1U,
    };
    uint8_t digest[sizeof(expectedDigest)]{};
    const mbedtls_md_info_t* sha256 =
        mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    const bool matches = sha256 != nullptr &&
        mbedtls_md(sha256, certificate.get(), certificateLength, digest) == 0 &&
        std::memcmp(digest, expectedDigest, sizeof(expectedDigest)) == 0;
    std::memset(digest, 0, sizeof(digest));
    std::memset(certificate.get(), 0, 2048U);
    return matches;
#else
    std::memset(certificate.get(), 0, 2048U);
    return false;
#endif
}

}  // namespace

ProvisioningPortal::ProvisioningPortal(
    ProvisioningService& provisioningService)
    : _provisioningService(provisioningService)
    , _httpServer(80U)
    , _webSocketServer(81U)
    , _activeClient(kNoClient)
    , _lastActivityMs(0U)
    , _authenticated(false)
    , _started(false)
    , _completed(false)
    , _authenticationAttempts(0U)
{
}

bool ProvisioningPortal::begin()
{
    if (_started || !provisioning::setupAccessPointConfigured()) {
        return false;
    }

    WiFi.mode(WIFI_AP);
    WiFi.setSleep(false);
    if (!WiFi.softAP(provisioning::SETUP_AP_SSID,
                     provisioning::SETUP_AP_PASSWORD, 1, false,
                     static_cast<uint8_t>(
                         provisioning::MAX_SETUP_AP_CLIENTS))) {
        WiFi.mode(WIFI_OFF);
        return false;
    }

    _httpServer.on("/", HTTP_GET, [this]() {
        _httpServer.send_P(200, "text/html; charset=utf-8", kSetupPage);
    });
    _httpServer.onNotFound([this]() {
        _httpServer.send(404, "text/plain", "Not found");
    });
    _httpServer.begin();

    _webSocketServer.onEvent(
        [this](uint8_t clientId, WStype_t type, uint8_t* payload,
               std::size_t length) {
            handleWebSocketEvent(clientId, type, payload, length);
        });
    _webSocketServer.begin();
    _started = true;
    return true;
}

void ProvisioningPortal::loop()
{
    if (!_started) {
        return;
    }
    _httpServer.handleClient();
    _webSocketServer.loop();
    if (_completed) {
        return;
    }
    if (_authenticated &&
        static_cast<uint32_t>(millis() - _lastActivityMs) >=
            kSessionTimeoutMs) {
        sendResult(_activeClient, "{\"type\":\"session_expired\"}");
        _webSocketServer.disconnect(_activeClient);
        _activeClient = kNoClient;
        _authenticated = false;
        _authenticationAttempts = 0U;
    }
}

void ProvisioningPortal::stop()
{
    if (!_started) {
        return;
    }
    _webSocketServer.close();
    _httpServer.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
    _activeClient = kNoClient;
    _authenticated = false;
    _started = false;
}

bool ProvisioningPortal::completed() const
{
    return _completed;
}

void ProvisioningPortal::handleWebSocketEvent(
    uint8_t clientId, WStype_t type, uint8_t* payload,
    std::size_t length)
{
    if (type == WStype_CONNECTED) {
        if (_activeClient != kNoClient) {
            _webSocketServer.disconnect(clientId);
            return;
        }
        _activeClient = clientId;
        _authenticated = false;
        _lastActivityMs = millis();
        sendResult(clientId, "{\"type\":\"auth_required\"}");
        return;
    }

    if (clientId != _activeClient) {
        if (type == WStype_TEXT && payload != nullptr) {
            std::memset(payload, 0, length);
        }
        return;
    }
    if (type == WStype_DISCONNECTED) {
        _activeClient = kNoClient;
        _authenticated = false;
        return;
    }
    if (type != WStype_TEXT) {
        return;
    }
    if (payload == nullptr || length == 0U ||
        length > kMaxMessageLength) {
        if (payload != nullptr) {
            std::memset(payload, 0, length);
        }
        sendResult(clientId, "{\"type\":\"error\",\"code\":\"INVALID_MESSAGE\"}");
        return;
    }
    if (_completed) {
        std::memset(payload, 0, length);
        return;
    }
    _lastActivityMs = millis();
    handleMessage(clientId, payload, length);
}

void ProvisioningPortal::handleMessage(
    uint8_t clientId, uint8_t* payload, std::size_t length)
{
    DynamicJsonDocument document(1024);
    const DeserializationError parseError =
        deserializeJson(document, reinterpret_cast<char*>(payload), length);
    if (parseError) {
        std::memset(payload, 0, length);
        sendResult(clientId, "{\"type\":\"error\",\"code\":\"INVALID_MESSAGE\"}");
        return;
    }

    if (!_authenticated) {
        char password[64]{};
        const bool passwordValid = isMessageType(document, "authenticate") &&
            readTextField(document, "password", password,
                          sizeof(password), 8U, sizeof(password) - 1U) &&
            authenticate(password, std::strlen(password));
        std::memset(payload, 0, length);
        if (!passwordValid) {
            std::memset(password, 0, sizeof(password));
            sendResult(clientId, "{\"type\":\"error\",\"code\":\"AUTH_FAILED\"}");
            _webSocketServer.disconnect(clientId);
            _activeClient = kNoClient;
            return;
        }
        std::memset(password, 0, sizeof(password));
        _authenticated = true;
        _lastActivityMs = millis();
        DynamicJsonDocument authDoc(128);
        authDoc["type"] = "authenticated";
        authDoc["firmwareVersion"] = constants::FW_VERSION_STRING;
        char authResponse[128]{};
        if (serializeJson(authDoc, authResponse, sizeof(authResponse)) > 0U) {
            sendResult(clientId, authResponse);
        } else {
            sendResult(clientId, "{\"type\":\"authenticated\"}");
        }
        return;
    }

    if (isMessageType(document, "get_keys")) {
        std::memset(payload, 0, length);
        DynamicJsonDocument keysDoc(256);
        keysDoc["type"] = "keys";
        keysDoc["rootKeyHex"] = provisioning::DEFAULT_ROOT_KEY_HEX;
        keysDoc["otaPublicKeyHex"] = provisioning::DEFAULT_OTA_PUBKEY_HEX;
        std::unique_ptr<char[]> response(new char[256]{});
        if (serializeJson(keysDoc, response.get(), 256U) > 0U) {
            sendResult(clientId, response.get());
        } else {
            sendResult(clientId, "{\"type\":\"error\",\"code\":\"CONFIG_INVALID\"}");
        }
        std::memset(response.get(), 0, 256U);
        return;
    }

    const JsonString certificateBase64 =
        document["certificateBase64"].as<JsonString>();
    if (!certificateBase64.isNull() && certificateBase64.size() > 0U) {
        if (certificateBase64.size() > kMaxCertificateBase64Size ||
            !isExpectedHiveMqCertificate(
                certificateBase64.c_str(), certificateBase64.size())) {
            std::memset(payload, 0, length);
            sendResult(clientId, "{\"type\":\"error\",\"code\":\"CERTIFICATE_INVALID\"}");
            return;
        }
    }

    std::unique_ptr<char[]> savedResponse(new char[384]{});
    if (saveConfiguration(document, savedResponse.get(), 384U)) {
        _completed = true;
        std::memset(payload, 0, length);
        sendResult(clientId, savedResponse.get());
    } else {
        std::memset(payload, 0, length);
        if (savedResponse[0] != '\0') {
            sendResult(clientId, savedResponse.get());
        } else {
            sendResult(clientId, "{\"type\":\"error\",\"code\":\"CONFIG_INVALID\",\"reason\":\"Paramètres invalides.\"}");
        }
    }
    std::memset(savedResponse.get(), 0, 384U);
}

bool ProvisioningPortal::authenticate(
    const char* password, std::size_t length) const
{
    if (password == nullptr ||
        length != std::strlen(provisioning::SETUP_AP_PASSWORD)) {
        return false;
    }
    uint8_t difference = 0U;
    for (std::size_t index = 0U; index < length; ++index) {
        difference |= static_cast<uint8_t>(
            password[index] ^ provisioning::SETUP_AP_PASSWORD[index]);
    }
    return difference == 0U;
}

bool ProvisioningPortal::saveConfiguration(JsonDocument& document,
                                           char* outResponse,
                                           std::size_t outResponseSize)
{
    auto writeError = [&](const char* code, const char* reason) {
        if (outResponse != nullptr && outResponseSize > 0U) {
            DynamicJsonDocument errDoc(256);
            errDoc["type"] = "error";
            errDoc["code"] = code;
            errDoc["reason"] = reason;
            serializeJson(errDoc, outResponse, outResponseSize);
        }
#ifdef ESP32_TARGET
        Serial.printf("[PROV][ERROR] %s: %s\n", code, reason);
#endif
    };

    char rootKeyHex[65]{};
    char otaPublicKeyHex[65]{};
    char deviceId[MqttIdentity::DeviceIdCapacity]{};
    char vehicleId[MqttIdentity::VehicleIdCapacity]{};
    types::MqttCredentials credentials{};
    uint8_t rootKey[ProvisioningService::RootKeySize]{};
    uint8_t otaPublicKey[ProvisioningService::OtaPubKeySize]{};
    const JsonString certificateBase64 =
        document["certificateBase64"].as<JsonString>();

    const bool hasCustomRootKey = readTextField(
        document, "rootKeyHex", rootKeyHex, sizeof(rootKeyHex), 64U, 64U);
    if (!hasCustomRootKey) {
        const std::size_t defaultLen =
            std::strlen(provisioning::DEFAULT_ROOT_KEY_HEX);
        if (defaultLen != 64U) {
            writeError("ROOT_KEY_INVALID", "Clé HMAC par défaut manquante (64 hex).");
            return false;
        }
        std::memcpy(rootKeyHex, provisioning::DEFAULT_ROOT_KEY_HEX, 65U);
    }

    const bool hasCustomOtaKey = readTextField(
        document, "otaPublicKeyHex", otaPublicKeyHex,
        sizeof(otaPublicKeyHex), 64U, 64U);
    if (!hasCustomOtaKey) {
        const std::size_t defaultLen =
            std::strlen(provisioning::DEFAULT_OTA_PUBKEY_HEX);
        if (defaultLen != 64U) {
            std::memset(rootKeyHex, 0, sizeof(rootKeyHex));
            writeError("OTA_KEY_INVALID", "Clé OTA par défaut manquante (64 hex).");
            return false;
        }
        std::memcpy(otaPublicKeyHex, provisioning::DEFAULT_OTA_PUBKEY_HEX, 65U);
    }

    if (!ProvisioningService::hexToBytes(rootKeyHex, rootKey, sizeof(rootKey))) {
        std::memset(rootKeyHex, 0, sizeof(rootKeyHex));
        std::memset(otaPublicKeyHex, 0, sizeof(otaPublicKeyHex));
        writeError("ROOT_KEY_INVALID", "Clé HMAC hexadécimale invalide.");
        return false;
    }
    if (!ProvisioningService::hexToBytes(
            otaPublicKeyHex, otaPublicKey, sizeof(otaPublicKey))) {
        std::memset(rootKeyHex, 0, sizeof(rootKeyHex));
        std::memset(otaPublicKeyHex, 0, sizeof(otaPublicKeyHex));
        std::memset(rootKey, 0, sizeof(rootKey));
        writeError("OTA_KEY_INVALID", "Clé OTA hexadécimale invalide.");
        return false;
    }

    const bool hasDeviceId =
        readTextField(document, "device_serial", deviceId, sizeof(deviceId),
                      1U, sizeof(deviceId) - 1U, true) ||
        readTextField(document, "deviceId", deviceId, sizeof(deviceId),
                      1U, sizeof(deviceId) - 1U, true);

    if (hasDeviceId && std::strcmp(deviceId, "AUTO") == 0) {
        if (!MqttIdentity::factoryDeviceId(deviceId, sizeof(deviceId))) {
            std::memset(rootKeyHex, 0, sizeof(rootKeyHex));
            std::memset(otaPublicKeyHex, 0, sizeof(otaPublicKeyHex));
            std::memset(rootKey, 0, sizeof(rootKey));
            std::memset(otaPublicKey, 0, sizeof(otaPublicKey));
            writeError("DEVICE_ID_INVALID", "Impossible de générer l'identifiant AUTO.");
            return false;
        }
    }

    if (!hasDeviceId || !MqttIdentity::isValidDeviceId(deviceId)) {
        std::memset(rootKeyHex, 0, sizeof(rootKeyHex));
        std::memset(otaPublicKeyHex, 0, sizeof(otaPublicKeyHex));
        std::memset(rootKey, 0, sizeof(rootKey));
        std::memset(otaPublicKey, 0, sizeof(otaPublicKey));
        writeError("DEVICE_ID_INVALID", "Numéro de série invalide (lettres, chiffres, - ou _ uniquement).");
        return false;
    }

    if (!readTextField(document, "vehicleId", vehicleId, sizeof(vehicleId),
                       1U, sizeof(vehicleId) - 1U, true)) {
        const std::size_t deviceLen = std::strlen(deviceId);
        const std::size_t copyLen =
            deviceLen < sizeof(vehicleId) ? deviceLen : (sizeof(vehicleId) - 1U);
        std::memcpy(vehicleId, deviceId, copyLen);
        vehicleId[copyLen] = '\0';
    }
    if (!MqttIdentity::isValidVehicleId(vehicleId)) {
        std::memset(rootKeyHex, 0, sizeof(rootKeyHex));
        std::memset(otaPublicKeyHex, 0, sizeof(otaPublicKeyHex));
        std::memset(rootKey, 0, sizeof(rootKey));
        std::memset(otaPublicKey, 0, sizeof(otaPublicKey));
        writeError("DEVICE_ID_INVALID", "Identifiant trop long (max 31 caractères) ou invalide.");
        return false;
    }

    if (!readTextField(document, "mqttClientId", credentials.clientId,
                       sizeof(credentials.clientId), 1U,
                       sizeof(credentials.clientId) - 1U, true)) {
        const std::size_t deviceLen = std::strlen(deviceId);
        const std::size_t copyLen =
            deviceLen < sizeof(credentials.clientId)
                ? deviceLen
                : (sizeof(credentials.clientId) - 1U);
        std::memcpy(credentials.clientId, deviceId, copyLen);
        credentials.clientId[copyLen] = '\0';
    }

    const bool hasMqttCreds =
        (readTextField(document, "broker_username", credentials.username,
                       sizeof(credentials.username), 1U,
                       sizeof(credentials.username) - 1U, true) ||
         readTextField(document, "mqttUsername", credentials.username,
                       sizeof(credentials.username), 1U,
                       sizeof(credentials.username) - 1U, true)) &&
        (readTextField(document, "broker_password", credentials.password,
                       sizeof(credentials.password), 1U,
                       sizeof(credentials.password) - 1U) ||
         readTextField(document, "mqttPassword", credentials.password,
                       sizeof(credentials.password), 1U,
                       sizeof(credentials.password) - 1U));

    if (!hasMqttCreds) {
        std::memset(rootKeyHex, 0, sizeof(rootKeyHex));
        std::memset(otaPublicKeyHex, 0, sizeof(otaPublicKeyHex));
        std::memset(rootKey, 0, sizeof(rootKey));
        std::memset(otaPublicKey, 0, sizeof(otaPublicKey));
        std::memset(&credentials, 0, sizeof(credentials));
        writeError("MQTT_CREDS_INVALID", "Username ou mot de passe MQTT invalide ou trop long.");
        return false;
    }

    if (_provisioningService.isProvisioned()) {
        std::memset(rootKeyHex, 0, sizeof(rootKeyHex));
        std::memset(otaPublicKeyHex, 0, sizeof(otaPublicKeyHex));
        std::memset(rootKey, 0, sizeof(rootKey));
        std::memset(otaPublicKey, 0, sizeof(otaPublicKey));
        std::memset(&credentials, 0, sizeof(credentials));
        writeError("ALREADY_PROVISIONED", "Boîtier déjà provisionné en mémoire NVS.");
        return false;
    }

    const char* certBase64Ptr = nullptr;
    std::unique_ptr<char[]> defaultCertBuffer;
    if (!certificateBase64.isNull() && certificateBase64.size() > 0U) {
        certBase64Ptr = certificateBase64.c_str();
    } else {
        const std::size_t defaultCertLen = strlen_P(kDefaultHiveMqCertBase64);
        defaultCertBuffer.reset(new char[defaultCertLen + 1U]{});
        strcpy_P(defaultCertBuffer.get(), kDefaultHiveMqCertBase64);
        certBase64Ptr = defaultCertBuffer.get();
    }

    bool stored = _provisioningService.provisionDevice(
        rootKey, sizeof(rootKey), otaPublicKey, sizeof(otaPublicKey),
        credentials, deviceId, vehicleId, certBase64Ptr);

    if (!stored) {
        writeError("NVS_WRITE_FAILED", "Échec d'enregistrement en mémoire NVS.");
    } else if (outResponse != nullptr && outResponseSize > 0U) {
        DynamicJsonDocument respDoc(384);
        respDoc["type"] = "saved";
        respDoc["deviceId"] = deviceId;
        respDoc["rootKeyHex"] = rootKeyHex;
        respDoc["otaPublicKeyHex"] = otaPublicKeyHex;
        stored = serializeJson(respDoc, outResponse, outResponseSize) > 0U;
        if (!stored) {
            writeError("RESPONSE_ERROR", "Configuration enregistrée, erreur de réponse.");
        }
    }

    std::memset(rootKeyHex, 0, sizeof(rootKeyHex));
    std::memset(otaPublicKeyHex, 0, sizeof(otaPublicKeyHex));
    std::memset(rootKey, 0, sizeof(rootKey));
    std::memset(otaPublicKey, 0, sizeof(otaPublicKey));
    std::memset(&credentials, 0, sizeof(credentials));
    return stored;
}

void ProvisioningPortal::sendResult(
    uint8_t clientId, const char* response)
{
    _webSocketServer.sendTXT(clientId, response);
}

}  // namespace services
}  // namespace fortico
