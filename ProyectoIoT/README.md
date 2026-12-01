# Control de accesos NFC con MySQL (InfinityFree)

Archivos:
- `nfc_web.ino`  -> código del Photon (es el mismo de antes, no cambió).
- `index.php`    -> panel administrativo. Lee el Photon con getVariable/callFunction.
- `api.php`      -> guarda y lee en MySQL (personas, fotos e historial).
- `api_habitaciones.php` -> API de habitaciones e historial de accesos por habitación.
- `config.php`   -> datos de conexión a tu base de datos.

## Cómo funciona
1. La página lee las variables del Photon cada 2 segundos.
2. Cuando ve accesos nuevos en el historial del Photon, los copia a MySQL (sin duplicarlos).
3. El lector RFID RC522 está vinculado a la habitación 101. Al seleccionarlo en el plano,
   el panel derecho muestra los accesos concedidos y denegados asociados a esa habitación.
4. Al registrar a alguien, se guardan en MySQL la habitación y las fechas de entrada y salida.
   El backend calcula la vigencia con su hora; el panel sincroniza la lista del Photon para
   habilitar la tarjeta durante la estancia y quitarla al terminar. Las entradas futuras se
   agregan al Photon al llegar el check-in.
5. El historial y la lista de personas que ves en la página vienen de MySQL.

Las tablas y columnas nuevas se crean automáticamente al abrir el panel: habitaciones,
historial de cambios de estado, fechas de estancia en `personas` y habitación en `accesos`.

IMPORTANTE: los accesos se copian a MySQL solo mientras la página está abierta en algún navegador.
El Photon recuerda los últimos 8 accesos; si pasan más de 8 con la página cerrada, los más
viejos se pierden.

## Publicar en InfinityFree
1. En el panel: "MySQL Databases" -> crea una base de datos (por ejemplo "accesos").
   Anota el host (algo como sql123.infinityfree.com), el nombre completo de la base de datos
   (con prefijo, como if0_12345678_accesos) y el usuario. La contraseña es la de tu cuenta de hosting.
2. Edita `config.php` con esos cuatro datos.
3. En `index.php`, configura tu token de Particle en `var token` (el deviceId ya está configurado).
4. Sube `index.php`, `api.php`, `api_habitaciones.php` y `config.php` a la carpeta `htdocs` de tu hosting.
   Abre la página desde tu dirección (no con doble clic): `api.php` tiene que estar en el mismo sitio.
5. Las tablas se crean solas al abrir la página. Puedes verlas en phpMyAdmin
   (tablas `personas` y `accesos`).

## Si algo falla
- Chip "Base de datos: error": el mensaje aparece en rojo debajo del formulario. Casi siempre es
  un dato mal escrito en `config.php` (host, nombre de la base de datos, usuario o contraseña).
- Chip "Photon: sin conexión": revisa el token y que el Photon esté en línea.
- Si una persona con estancia vigente no aparece en el Photon, presiona "Sincronizar con Photon"
  en su ficha para reconciliar las tarjetas activas con el backend.
- La habilitación y deshabilitación por fechas se sincroniza mientras el panel está abierto,
  visible y conectado al Photon. Mantén la pestaña visible para aplicar los cambios al llegar
  el check-in o check-out.
- El lector conserva una lista local de UID; por ello el backend no valida cada lectura NFC
  en tiempo real. Para garantizar la vigencia aunque el panel esté cerrado o desconectado,
  el firmware tendría que consultar el backend antes de conceder cada acceso.

## Seguridad
Es un proyecto personal y no tiene contraseña: quien conozca la dirección de tu página puede
ver el historial y modificar personas. Además, tu token de Particle queda visible en el código
de `index.php` para cualquiera que abra la página. El control de fechas es una capa adicional,
no una protección criptográfica contra la clonación de tarjetas.
