// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
'use strict';
// The page in Spanish or English (OH! QUE BACAN fork), following the browser's language. The page and its scripts are written in
// English; T() looks a text up here when it is shown. A text that is not listed stays in English. Logs always stay in English.
const NX_ES = /^es\b/i.test(new URLSearchParams(location.search).get('lang') || navigator.language || '');
const NX_TEXTS = {
  // join page
  'Join the room': 'Entra a la sala',
  'Enter the ID and password shown on the other Switch.': 'Escribe el ID y la clave que salen en la otra Switch.',
  Password: 'Clave',
  'Your name': 'Tu nombre',
  '(optional)': '(opcional)',
  'Shown to the host': 'Lo ve quien te invitó',
  Join: 'Entrar',
  'Connecting…': 'Conectando…',
  Online: 'En línea',
  'No internet': 'Sin internet',
  'Where do I find the codes?': '¿Dónde veo los códigos?',
  'On the Switch, open the room in OQB Remote Play. A Mac or PC with the Switch connected to it works too.':
    'En la Switch, abre la sala en OQB Remote Play. También sirve una Mac o PC con la Switch conectada.',
  'Choose Invite, then open the link or scan the QR code. You join without typing anything.':
    'Toca Invitar y abre el enlace o escanea el QR. Así entras sin escribir nada.',
  'Asked for codes? They are the ID and password on that same screen.': '¿Te pide códigos? Son el ID y la clave de esa misma pantalla.',
  'Hide the ID and password': 'Ocultar el ID y la clave',
  'For when you share your screen': 'Para cuando transmites tu pantalla',
  'Add it to your Home Screen': 'Ponla en tu pantalla de inicio',
  'It opens in full screen': 'Así se abre a pantalla completa',
  'It opens in its own window': 'Se abre en su propia ventana',
  'Tap the Share button in Safari, choose Add to Home Screen, then open OQB Remote Play from there.':
    'Toca el botón Compartir de Safari, elige Agregar a inicio y ábrela desde ahí.',
  'More options': 'Más opciones',
  'Updates and more information': 'Actualizaciones y más información',
  'Check for updates': 'Buscar actualizaciones',
  'Export logs': 'Guardar el reporte de fallas',
  'See all versions': 'Ver todas las versiones',
  'Based on NX Remote Play, by': 'Basada en NX Remote Play, de',
  '. GPL-2.0 license.': '. Licencia GPL-2.0.',
  // connection
  Ready: 'En línea',
  'Enter the five-character ID and password.': 'Escribe los dos códigos completos. Son cinco letras o números cada uno.',
  'This link is no longer valid: the host session it belonged to has ended. Ask for the current link, or enter the ID and password.':
    'Este enlace ya venció. Pide el nuevo o escribe el ID y la clave.',
  'The bridge is offline or already has a viewer.': 'La sala está cerrada o ya está llena.',
  'No active bridge is available with that ID and password. Check the host and Switch connection.':
    'No encontramos esa Switch. Revisa los códigos y que siga conectada a la computadora.',
  'Invalid connection response.': 'La computadora respondió algo que no entendimos. Vuelve a intentarlo.',
  'Invalid connection servers.': 'La computadora respondió algo que no entendimos. Vuelve a intentarlo.',
  'Relay connections are unsupported.': 'Esta conexión no se puede usar desde el navegador.',
  'Only direct connection discovery is supported.': 'Esta conexión no se puede usar desde el navegador.',
  'The computer did not answer. Check that OQB Remote Play is open there.': 'La computadora no respondió. Revisa que tenga OQB Remote Play abierto.',
  'Could not reach the computer. Check your network.': 'No pudimos llegar a la computadora. Revisa tu red.',
  'Connection ended. You can reconnect.': 'Se cortó la conexión. Puedes volver a entrar.',
  'The browser connection closed during setup or playback. You can reconnect.': 'Se cortó la conexión. Puedes volver a entrar.',
  'The browser could not open the connection. Check the certificate warning and network.':
    'El navegador no pudo conectar. Acepta el aviso de seguridad de la página y revisa tu red.',
  'Connection ended.': 'La sala se cerró.',
  'No room answered. Check the ID and password, and that OQB Remote Play is open on the Switch or the computer.':
    'Ninguna sala respondió. Revisa el ID y la clave, y que la Switch o la computadora tenga OQB Remote Play abierto.',
  'Could not reach the public networks. Check your internet.': 'No hay conexión con las redes públicas. Revisa tu internet.',
  'The room is full. Try again when someone leaves.': 'La sala está llena. Prueba cuando alguien salga.',
  'The two connections could not reach each other directly. Try from another Wi-Fi or with mobile data.':
    'Los dos internet no lograron conectarse entre sí. Prueba desde otro Wi-Fi o con datos móviles.',
  'This browser cannot join with the code.': 'Este navegador no puede entrar con el código.',
  'Could not establish the video connection.': 'No pudimos recibir la imagen. Vuelve a intentarlo.',
  'Connection failed.': 'No se pudo conectar. Vuelve a intentarlo.',
  'Connected • Waiting for video': 'Conectada • Esperando la imagen',
  'Connected • You have control': 'Conectada • Tienes el control',
  'Connected • View only': 'Conectada • Solo estás mirando',
  'Restoring controls automatically...': 'Recuperando los controles…',
  Connecting: 'Conectando',
  Connected: 'Conectada',
  // updates
  'Checking...': 'Buscando…',
  'Up to date': 'Al día',
  'Could not check': 'No se pudo revisar',
  'Not checked': 'Sin revisar',
  'Update available': 'Hay una versión nueva',
  'Open releases page': 'Ver la versión nueva',
  Later: 'Después',
  // stream page
  'Hide UI': 'Ocultar',
  'Hide the interface (H)': 'Ocultar los botones (H)',
  Menu: 'Menú',
  View: 'Imagen',
  Fullscreen: 'Pantalla completa',
  Sound: 'Sonido',
  'Sharper picture': 'Imagen más nítida',
  'Stats on picture': 'Datos sobre la imagen',
  'Numbers drawn over the picture: frame rate, or full details': 'Muestra los FPS o todos los detalles sobre la imagen',
  'Full screen on rotate': 'Pantalla completa al girar',
  'Turning the phone to landscape hides the interface so the picture fills the screen; turning back brings it back':
    'Al poner el teléfono de lado, la imagen llena la pantalla. Al enderezarlo vuelven los botones',
  Controls: 'Controles',
  Controller: 'Control',
  'Off: this page sends no gamepad, keyboard or HOME input and takes no player place on the Switch':
    'Apagado: no mandas botones y no ocupas lugar de jugador en la Switch',
  'On-screen buttons': 'Botones en pantalla',
  'Touch screen': 'Pantalla táctil',
  'Lets you tap and drag on the picture as the Switch touch screen': 'Toca y arrastra sobre la imagen como en la pantalla de la Switch',
  'Configure controller': 'Configurar el control',
  'Controller layout': 'Botones del control',
  'Press a button or move a stick to see its number, then choose where it goes. Controller input pauses while editing.':
    'Presiona un botón o mueve una palanca para ver su número y elige qué hace. Mientras editas, el control queda en pausa.',
  'Save layout': 'Guardar',
  'Reset layout': 'Volver a lo normal',
  Cancel: 'Cancelar',
  'Install as an app': 'Instalar como app',
  Disconnect: 'Salir de la sala',
  'Switch screen': 'Pantalla de la Switch',
  'Switch controls': 'Controles de la Switch',
  'Left stick': 'Palanca izquierda',
  'Right stick': 'Palanca derecha',
  'Stream menu': 'Menú del juego',
  'Stream menu. Drag to move.': 'Menú del juego. Arrástralo para moverlo.',
  'Tap anywhere for full screen': 'Toca la pantalla para verla completa',
  'Draws the picture with a sharper enlarging filter when it is shown larger than 1280x720': 'Mejora la imagen cuando se ve más grande que 1280x720',
  "What your controller's buttons do on the Switch": 'Qué hace cada botón de tu control en la Switch',
  'Asks GitHub whether a newer release is out': 'Revisa si ya salió una versión nueva',
  "Saves this page's log as a text file to send with a problem report": 'Guarda un archivo de texto para contar una falla',
  Off: 'No',
  On: 'Sí',
  Details: 'Detalles',
  'Not supported here': 'No disponible aquí',
  Unavailable: 'No disponible',
  Cubic: 'Cúbica',
  // stream page, redesigned
  "Waiting for the picture…": "Esperando la imagen…",
  "View only": "Solo estás mirando",
  "Fill the screen": "Llenar la pantalla",
  'Trims the edges a little': 'Recorta un poco los bordes',
  "Lighter sharpening": "Filtro más ligero",
  "Try it if the picture stutters": "Pruébalo si la imagen se traba",
  "Configure": "Configurar",
  "Show everything": "Mostrar todo",
  "Full screen on iPhone": "Pantalla completa en iPhone",
  "On iPhone, a web page cannot hide the browser's bars. Opened from your Home Screen, it can:": "En iPhone, una página no puede quitar las barras del navegador. Desde tu pantalla de inicio sí:",
  "Tap the Share button in Safari.": "Toca el botón Compartir de Safari.",
  "Choose Add to Home Screen.": "Elige Agregar a inicio.",
  "Open OQB Remote Play from there and enter the ID and password.": "Abre OQB Remote Play desde ahí y escribe el ID y la clave.",
  "Got it": "Entendido",
  "Turn the phone sideways to see it bigger": "Pon el teléfono de lado para verlo más grande",
  "Press Esc to leave full screen": "Presiona Esc para salir de la pantalla completa",
  "Press H to bring the buttons back": "Presiona H para mostrar los botones",
  "Up": "Arriba",
  "Down": "Abajo",
  "Left": "Izquierda",
  "Right": "Derecha",
  "No controller": "Sin control",
  "Pro Controller": "Control Pro",
  "Using your own buttons.": "Con los botones que elegiste.",
  "Ready to play. You can change its buttons any time.": "Listo para jugar. Puedes cambiar sus botones cuando quieras.",
  "If a button does not match, configure it.": "Si un botón no coincide, configúralo.",
  "Left stick click": "Presionar la palanca izquierda",
  "Right stick click": "Presionar la palanca derecha",
  "D-pad left": "Cruz izquierda",
  "D-pad up": "Cruz arriba",
  "D-pad right": "Cruz derecha",
  "D-pad down": "Cruz abajo",
  // arranging the on-screen buttons
  'Arrange buttons': 'Acomodar botones',
  'Size, place and transparency': 'Tamaño, lugar y transparencia',
  'Ready-made layouts': 'Acomodos listos',
  Normal: 'Normal',
  Big: 'Grandes',
  Small: 'Pequeños',
  Retro: 'Retro',
  Mine: 'Propio',
  Size: 'Tamaño',
  Transparency: 'Transparencia',
  Reset: 'Restablecer',
  Done: 'Listo',
  'Drag a group or the panel to move it.': 'Arrastra un grupo o el panel para moverlo.',
  'ZL, L and minus': 'ZL, L y menos',
  'ZR, R and plus': 'ZR, R y más',
  Arrows: 'Cruceta',
  'A, B, X and Y': 'A, B, X y Y',
  // floating menu
  Home: 'Botón HOME',
  Exit: 'Salir de la sala',
  'Press a controller button first.': 'Primero presiona un botón del control.',
  'Controls are not available yet.': 'Todavía no tienes los controles.',
  'Turn the controller on to send HOME.': 'Enciende el control para usar HOME.',
  // controller.js
  'Controller access requires a secure browser connection. Open the HTTPS browser link. On-screen controls are available.':
    'Para usar un control hace falta el enlace seguro (HTTPS). Puedes usar los botones en pantalla.',
  'This browser does not expose controller input. On-screen controls are available.':
    'Este navegador no acepta controles. Puedes usar los botones en pantalla.',
  'Browser blocked controller access. On-screen controls are available.': 'El navegador bloqueó el control. Puedes usar los botones en pantalla.',
  'Press a controller button to detect your gamepad.': 'Presiona un botón de tu control para reconocerlo.',
  'Pressed buttons: ': 'Botones presionados: ',
  none: 'ninguno',
  ' • Axes: ': ' • Palancas: ',
  Unassigned: 'Sin usar',
  'Button ': 'Botón ',
  'Axis ': 'Palanca ',
  'Left stick horizontal': 'Palanca izquierda, a los lados',
  'Left stick vertical': 'Palanca izquierda, arriba y abajo',
  'Right stick horizontal': 'Palanca derecha, a los lados',
  'Right stick vertical': 'Palanca derecha, arriba y abajo',
  ' Reverse direction': ' Al revés',
  'Controller layout saved.': 'Listo, guardamos tus botones.',
  'Layout applied for this visit; browser storage is unavailable.': 'Listo por esta vez. El navegador no deja guardarlo.',
};
function T(text) {
  if (!NX_ES) return text;
  if (Object.hasOwn(NX_TEXTS, text)) return NX_TEXTS[text];
  const update = /^Update available: (.+)$/.exec(text);
  if (update) return 'Hay una nueva: ' + update[1];
  const version = /^Version (\S+) is out\. This page is (\S+)\.$/.exec(text);
  if (version) return `Ya salió la ${version[1]}. Esta página es la ${version[2]}.`;
  return text;
}
// The page itself: every text, hint and label already in it.
(() => {
  document.documentElement.lang = NX_ES ? 'es' : 'en';
  document.title = 'OQB Remote Play';
  if (!NX_ES) return;
  const walker = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
  while (walker.nextNode()) {
    const node = walker.currentNode,
      text = node.data.replace(/\s+/g, ' ').trim();
    if (!text || /^(SCRIPT|STYLE)$/.test(node.parentNode.tagName)) continue;
    const shown = T(text);
    if (shown !== text) node.data = node.data.replace(/^(\s*)[\s\S]*?(\s*)$/, (all, before, after) => before + shown + after);
  }
  for (const name of ['placeholder', 'title', 'aria-label', 'alt'])
    for (const node of document.querySelectorAll(`[${name}]`)) node.setAttribute(name, T(node.getAttribute(name)));
})();
