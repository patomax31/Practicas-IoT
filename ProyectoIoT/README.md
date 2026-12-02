# Control de accesos NFC con MySQL (InfinityFree)

Archivos:
- `iot-prueba.ino` -> firmware del Photon, lector RFID, servo y botón D3.
- `index.php`    -> panel administrativo. Lee el Photon con getVariable/callFunction.
- `api.php`      -> guarda y lee en MySQL (personas, fotos e historial).
- `api_habitaciones.php` -> API de habitaciones e historial de accesos por habitación.
- `config.php`   -> datos de conexión a tu base de datos.

## Cómo funciona
1. La página lee las variables del Photon cada 2 segundos.
2. Cuando ve accesos nuevos en el historial del Photon, los copia a MySQL (sin duplicarlos).
3. El lector RFID RC522 se puede asignar desde el panel a una habitación entre la 101 y la 108.
   Al cambiarlo, se vacía primero la lista anterior del Photon y solo se cargan credenciales
   asignadas a la nueva habitación.
4. Al registrar a alguien, se seleccionan la habitación y las fechas de entrada y salida.
   El Photon guarda esas fechas y comprueba cada lectura; una tarjeta de otra habitación,
   con estancia futura o vencida no abre la puerta. Las entradas futuras se programan y se
   habilitan al llegar el check-in, incluso si el panel se cierra.
5. El historial y la lista de personas que ves en la página vienen de MySQL.
6. El botón conectado entre D3 y GND abre la puerta y alterna el estado de la habitación entre
   ADENTRO y AFUERA. El estado se conserva en la memoria del Photon y se refleja en el panel.
   Las habitaciones muestran solo esos dos estados y cada una tiene su historial de cambios
   y accesos.
7. En "Personas registradas", el botón "Editar" permite modificar nombre, UID de tarjeta,
   habitación y fechas de estancia. El historial de accesos previo conserva los UID originales.

Las tablas y columnas nuevas se crean automáticamente al abrir el panel: habitaciones,
historial de cambios de estado, asignación del lector, fechas de estancia en `personas` y
habitación en `accesos`.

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
- Sube `iot-prueba.ino` al Photon para habilitar las nuevas funciones `vigencia`,
  `asigHab` y `setEstadoHab`, así como las variables `roomNum` y `roomState`.
  Conecta el pulsador entre D3 y GND; usa `INPUT_PULLUP` interno.
- La hora del Photon debe estar sincronizada con Particle para validar las fechas. Si el lector
  se reinicia sin conexión y todavía no tiene una hora válida, deniega el acceso por seguridad.
- El historial de accesos se copia a MySQL mientras el panel está abierto. El Photon conserva
  únicamente los últimos 8 eventos, así que los eventos más antiguos pueden perderse si el panel
  permanece cerrado durante más de 8 accesos.

## Seguridad
Es un proyecto personal y no tiene contraseña: quien conozca la dirección de tu página puede
ver el historial y modificar personas. Además, tu token de Particle queda visible en el código
de `index.php` para cualquiera que abra la página. El control de fechas es una capa adicional,
no una protección criptográfica contra la clonación de tarjetas.
