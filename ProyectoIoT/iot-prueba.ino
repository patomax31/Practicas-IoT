// Particle Photon: control de acceso NFC + página web (con Particle variables)
//
// Sin webhooks ni servidor. El Photon decide solo y expone sus datos como
// variables y funciones de la nube, que la página lee con getVariable/callFunction.
//
// Variables (se leen desde la página):
//   estado     -> "Esperando", "Permitido: Ana" o "Denegado"
//   historial  -> últimos accesos en JSON (el más nuevo primero)
//   personas   -> personas registradas en JSON
//   uidlibre   -> UID de la última tarjeta desconocida (para registrarla desde la página)
//
// Funciones (las llama la página):
//   agregar("UID,Nombre") -> registra a una persona (se guarda en la memoria del Photon)
//   borrar("UID")         -> elimina a una persona
//   vigencia("UID,checkin,checkout,habitacion") -> limita acceso y estancia
//   asigHab("101")                   -> asigna el lector a una habitación
//   setEstadoHab("ocupado"|"desocupado") -> sincroniza el estado
//   roomNum y roomState              -> habitación asignada y estado actual
//
// Tarjeta registrada  -> suena el tono de "correcto" y se abre el servo.
// Tarjeta desconocida -> suena el tono de "incorrecto".
// El servo, una vez abierto, no se cierra mientras el sensor infrarrojo detecte
// algo; se cierra cuando deja de detectar (y pasó el tiempo mínimo de apertura).

#include "Particle.h"
#include <MFRC522.h>
#include <stdlib.h>

// Pines
#define SS_PIN    A2
#define RST_PIN   D2
#define SERVO_PIN D0
#define BUZZER_PIN WKP   // buzzer de 2 pines: un pin a WKP y el otro a GND
#define IR_PIN    D1    // salida (OUT) del sensor infrarrojo de obstáculos
#define BUTTON_PIN D3   // botón conectado entre D3 y GND

// El módulo infrarrojo típico (FC-51, TCRT5000) pone su salida en LOW cuando
// detecta un obstáculo. Si el tuyo hace lo contrario, cambia esto a false.
#define IR_DETECTA_EN_BAJO true

// Ángulos del servo
#define ANGLE_CLOSED 0
#define ANGLE_OPEN   90

// Tiempos (ms)
#define OPEN_TIME  2000   // tiempo mínimo que el servo se queda abierto
#define LIBRE_MS    500   // el sensor debe estar libre este tiempo antes de cerrar

// Límites (las variables de la nube aceptan máximo 622 caracteres)
#define MAX_PERSONAS 12
#define MAX_HIST     8
#define MAGIC        0xA5C4
#define LEGACY_MAGIC 0xA5C3
#define BUTTON_DEBOUNCE_MS 50

struct Persona {
  char uid[21];
  char nombre[13];   // máximo 12 caracteres
  uint8_t habitacion;
  uint32_t checkin;
  uint32_t checkout;
};

struct Datos {
  uint16_t magic;
  uint8_t  n;
  Persona  p[MAX_PERSONAS];
};

struct PersonaAnterior {
  char uid[21];
  char nombre[13];
};

struct DatosAnteriores {
  uint16_t magic;
  uint8_t n;
  PersonaAnterior p[MAX_PERSONAS];
};

struct Registro {
  char     uid[21];
  char     nombre[13];
  bool     ok;
  uint32_t t;        // hora en formato Unix (UTC)
  uint8_t  habitacion;
};

Datos datos;
Registro hist[MAX_HIST];
int nHist = 0;

MFRC522 mfrc522(SS_PIN, RST_PIN);
Servo myServo;

// Variables de la nube
String estado    = "Esperando";
String historial = "[]";
String personas  = "[]";
String uidlibre  = "";
String estadoHabitacion = "desocupado";
int habitacionLector = 101;

unsigned long servoReturnAt = 0;     // antes de este momento el servo no se cierra
unsigned long ultimaDeteccion = 0;   // última vez que el sensor vio algo
unsigned long estadoVolverAt = 0;
unsigned long buttonChangedAt = 0;
bool servoOpen = false;
bool buttonLastRead = HIGH;
bool buttonStable = HIGH;
uint8_t estadoHabitacionCode = 0;    // 0 = afuera, 1 = adentro
String estadoAbierto = "";           // texto de estado mientras el servo está abierto

// ---------- Sonidos del buzzer ----------
// Cada nota es {frecuencia en Hz, duración en ms}. Frecuencia 0 = silencio.
// Con buzzer pasivo se oyen tonos distintos; con buzzer activo se distinguen por el ritmo.
struct Nota {
  uint16_t freq;
  uint16_t ms;
};

// Correcto: dos pitidos cortos, el segundo más agudo
const Nota SONIDO_OK[]    = { {1200, 120}, {0, 60}, {1800, 220} };
// Incorrecto: dos zumbidos largos y graves
const Nota SONIDO_ERROR[] = { {300, 350}, {0, 100}, {300, 350} };

const Nota* sonActual = NULL;
int sonLen = 0;
int sonIdx = 0;
unsigned long sonHasta = 0;

void iniciarNota() {
  const Nota& n = sonActual[sonIdx];
  if (n.freq > 0) tone(BUZZER_PIN, n.freq, n.ms);
  sonHasta = millis() + n.ms;
}

void reproducir(const Nota* sonido, int cantidad) {
  noTone(BUZZER_PIN);
  sonActual = sonido;
  sonLen = cantidad;
  sonIdx = 0;
  iniciarNota();
}

void abrirPuerta(unsigned long now, const String& mensaje) {
  myServo.write(ANGLE_OPEN);
  servoOpen = true;
  servoReturnAt = now + OPEN_TIME;
  ultimaDeteccion = now;
  estadoAbierto = mensaje;
  estado = mensaje;
  estadoVolverAt = 0;
  reproducir(SONIDO_OK, sizeof(SONIDO_OK) / sizeof(SONIDO_OK[0]));
}

// Avanza el sonido sin bloquear el loop
void actualizarSonido() {
  if (sonActual == NULL || millis() < sonHasta) return;
  sonIdx++;
  if (sonIdx >= sonLen) {
    noTone(BUZZER_PIN);
    pinMode(BUZZER_PIN, OUTPUT);
    digitalWrite(BUZZER_PIN, LOW);   // el buzzer queda sin corriente
    sonActual = NULL;
  } else {
    iniciarNota();
  }
}

// true si el sensor infrarrojo está detectando algo
bool hayObstaculo() {
  bool nivel = digitalRead(IR_PIN);
  return IR_DETECTA_EN_BAJO ? !nivel : nivel;
}

// ---------- Memoria (EEPROM) ----------
void guardarDatos() {
  EEPROM.put(0, datos);
}

void cargarDatos() {
  uint16_t magic = 0;
  EEPROM.get(0, magic);

  if (magic == LEGACY_MAGIC) {
    DatosAnteriores anteriores;
    EEPROM.get(0, anteriores);
    memset(&datos, 0, sizeof(datos));
    datos.magic = MAGIC;
    datos.n = anteriores.n <= MAX_PERSONAS ? anteriores.n : 0;
    for (int i = 0; i < datos.n; i++) {
      strncpy(datos.p[i].uid, anteriores.p[i].uid, sizeof(datos.p[i].uid) - 1);
      strncpy(datos.p[i].nombre, anteriores.p[i].nombre, sizeof(datos.p[i].nombre) - 1);
    }
    guardarDatos();
  } else if (magic == MAGIC) {
    EEPROM.get(0, datos);
  } else {
    memset(&datos, 0, sizeof(datos));
    datos.magic = MAGIC;
    guardarDatos();
  }

  if (datos.n > MAX_PERSONAS) {
    memset(&datos, 0, sizeof(datos));
    datos.magic = MAGIC;
    guardarDatos();
  }
}

void guardarConfiguracionHabitacion() {
  EEPROM.put(sizeof(Datos), habitacionLector);
  EEPROM.put(sizeof(Datos) + sizeof(habitacionLector), estadoHabitacionCode);
}

void cargarConfiguracionHabitacion() {
  EEPROM.get(sizeof(Datos), habitacionLector);
  EEPROM.get(sizeof(Datos) + sizeof(habitacionLector), estadoHabitacionCode);

  if (habitacionLector < 101 || habitacionLector > 108) habitacionLector = 101;
  if (estadoHabitacionCode > 1) estadoHabitacionCode = 0;
  estadoHabitacion = estadoHabitacionCode ? "ocupado" : "desocupado";
  guardarConfiguracionHabitacion();
}

// ---------- Utilidades ----------
int buscarIndice(const char* uid) {
  for (int i = 0; i < datos.n; i++) {
    if (strcmp(uid, datos.p[i].uid) == 0) return i;
  }
  return -1;
}

// Deja solo dígitos hexadecimales en mayúsculas. Devuelve la longitud.
int limpiarUid(const String& in, char* out) {
  int k = 0;
  for (unsigned int i = 0; i < in.length() && k < 20; i++) {
    char c = toupper(in.charAt(i));
    if (isxdigit(c)) out[k++] = c;
  }
  out[k] = 0;
  return k;
}

bool uidValido(int len) {
  return len == 8 || len == 14 || len == 20;
}

void actualizarPersonas() {
  String s = "[";
  for (int i = 0; i < datos.n; i++) {
    if (i) s += ",";
    s += "{\"u\":\"";
    s += datos.p[i].uid;
    s += "\",\"n\":\"";
    s += datos.p[i].nombre;
    s += "\"}";
  }
  s += "]";
  personas = s;
}

void actualizarHistorial() {
  String s = "[";
  for (int i = 0; i < nHist; i++) {
    if (i) s += ",";
    s += "{\"n\":\"";
    s += hist[i].nombre;
    s += "\",\"u\":\"";
    s += hist[i].uid;
    s += "\",\"ok\":";
    s += hist[i].ok ? "1" : "0";
    s += ",\"t\":";
    s += String((unsigned long)hist[i].t);
    s += ",\"r\":";
    s += String(hist[i].habitacion);
    s += "}";
  }
  s += "]";
  historial = s;
}

void agregarHistorial(const char* uid, const char* nombre, bool ok) {
  memmove(&hist[1], &hist[0], (MAX_HIST - 1) * sizeof(Registro));
  strncpy(hist[0].uid, uid, 20);    hist[0].uid[20] = 0;
  strncpy(hist[0].nombre, nombre, 12); hist[0].nombre[12] = 0;
  hist[0].ok = ok;
  hist[0].t = Time.now();
  hist[0].habitacion = habitacionLector;
  if (nHist < MAX_HIST) nHist++;
  actualizarHistorial();
}

// ---------- Funciones de la nube ----------
// agregar("04A1B2C3,Ana")  ->  1 = listo, -1 = datos inválidos, -2 = ya existe, -3 = lista llena
int agregarFn(String arg) {
  int c = arg.indexOf(',');
  if (c < 0) return -1;

  char uid[21];
  int len = limpiarUid(arg.substring(0, c), uid);
  if (!uidValido(len)) return -1;

  String n = arg.substring(c + 1);
  n.trim();
  if (n.length() == 0) return -1;

  if (buscarIndice(uid) >= 0) return -2;
  if (datos.n >= MAX_PERSONAS) return -3;

  Persona& p = datos.p[datos.n];
  memset(&p, 0, sizeof(p));
  strcpy(p.uid, uid);
  int k = 0;
  for (unsigned int i = 0; i < n.length() && k < 12; i++) {
    char ch = n.charAt(i);
    if (ch == '"' || ch == '\\' || ch < 32) ch = ' ';   // evita romper el JSON
    p.nombre[k++] = ch;
  }
  datos.n++;
  guardarDatos();
  actualizarPersonas();

  if (uidlibre == String(uid)) uidlibre = "";
  return 1;
}

// borrar("04A1B2C3")  ->  1 = listo, -1 = UID inválido, -2 = no existe
int borrarFn(String arg) {
  char uid[21];
  int len = limpiarUid(arg, uid);
  if (!uidValido(len)) return -1;

  int i = buscarIndice(uid);
  if (i < 0) return -2;

  for (int j = i; j < datos.n - 1; j++) datos.p[j] = datos.p[j + 1];
  datos.n--;
  memset(&datos.p[datos.n], 0, sizeof(Persona));
  guardarDatos();
  actualizarPersonas();
  return 1;
}

// vigencia("04A1B2C3,1794527250,1794613650,101") -> 1 = actualizado
int vigenciaFn(String arg) {
  int primero = arg.indexOf(',');
  int segundo = primero < 0 ? -1 : arg.indexOf(',', primero + 1);
  int tercero = segundo < 0 ? -1 : arg.indexOf(',', segundo + 1);
  if (primero < 0 || segundo < 0 || tercero < 0) return -1;

  char uid[21];
  int len = limpiarUid(arg.substring(0, primero), uid);
  if (!uidValido(len)) return -1;

  String checkinText = arg.substring(primero + 1, segundo);
  String checkoutText = arg.substring(segundo + 1, tercero);
  String habitacionText = arg.substring(tercero + 1);
  for (unsigned int i = 0; i < checkinText.length(); i++) {
    if (!isDigit(checkinText.charAt(i))) return -1;
  }
  for (unsigned int i = 0; i < checkoutText.length(); i++) {
    if (!isDigit(checkoutText.charAt(i))) return -1;
  }
  for (unsigned int i = 0; i < habitacionText.length(); i++) {
    if (!isDigit(habitacionText.charAt(i))) return -1;
  }
  uint32_t checkin = (uint32_t)strtoul(checkinText.c_str(), NULL, 10);
  uint32_t checkout = (uint32_t)strtoul(checkoutText.c_str(), NULL, 10);
  int habitacion = habitacionText.toInt();
  if (checkin < 1000000000UL || checkout <= checkin
      || habitacion < 101 || habitacion > 108) return -1;

  int i = buscarIndice(uid);
  if (i < 0) return -2;

  datos.p[i].habitacion = (uint8_t)habitacion;
  datos.p[i].checkin = checkin;
  datos.p[i].checkout = checkout;
  guardarDatos();
  return 1;
}

// asigHab("101") -> 1 = asignada
int asignarHabitacionFn(String arg) {
  int numero = arg.toInt();
  if (numero < 101 || numero > 108) return -1;

  habitacionLector = numero;
  guardarConfiguracionHabitacion();
  return 1;
}

// setEstadoHab("ocupado"|"desocupado") -> 1 = actualizado
int actualizarEstadoHabitacionFn(String arg) {
  arg.trim();
  if (arg == "ocupado") {
    estadoHabitacionCode = 1;
    estadoHabitacion = "ocupado";
  } else if (arg == "desocupado") {
    estadoHabitacionCode = 0;
    estadoHabitacion = "desocupado";
  } else {
    return -1;
  }

  guardarConfiguracionHabitacion();
  return 1;
}

void actualizarBoton(unsigned long now) {
  bool lectura = digitalRead(BUTTON_PIN);
  if (lectura != buttonLastRead) {
    buttonLastRead = lectura;
    buttonChangedAt = now;
  }

  if (now - buttonChangedAt < BUTTON_DEBOUNCE_MS || lectura == buttonStable) return;
  buttonStable = lectura;
  if (buttonStable != LOW) return;

  estadoHabitacionCode = estadoHabitacionCode ? 0 : 1;
  estadoHabitacion = estadoHabitacionCode ? "ocupado" : "desocupado";
  guardarConfiguracionHabitacion();
  abrirPuerta(now, "Puerta abierta: botón D3");
}

// ---------- Programa principal ----------
void setup() {
  Serial.begin(9600);

  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  pinMode(IR_PIN, INPUT);
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  buttonLastRead = digitalRead(BUTTON_PIN);
  buttonStable = buttonLastRead;

  myServo.attach(SERVO_PIN);
  myServo.write(ANGLE_CLOSED);

  mfrc522.setSPIConfig();
  mfrc522.PCD_Init();

  Time.zone(-6);   // hora de México (la página muestra la hora de tu navegador)

  cargarDatos();
  cargarConfiguracionHabitacion();
  actualizarPersonas();

  Particle.variable("estado", estado);
  Particle.variable("historial", historial);
  Particle.variable("personas", personas);
  Particle.variable("uidlibre", uidlibre);
  Particle.variable("roomNum", habitacionLector);
  Particle.variable("roomState", estadoHabitacion);
  Particle.function("agregar", agregarFn);
  Particle.function("borrar", borrarFn);
  Particle.function("vigencia", vigenciaFn);
  Particle.function("asigHab", asignarHabitacionFn);
  Particle.function("setEstadoHab", actualizarEstadoHabitacionFn);

  Serial.println("Acerca una tarjeta NFC al lector...");
}

void loop() {
  unsigned long now = millis();
  actualizarBoton(now);

  if (mfrc522.PICC_IsNewCardPresent() && mfrc522.PICC_ReadCardSerial()) {

    char uid[21] = "";
    for (byte i = 0; i < mfrc522.uid.size && i < 10; i++) {
      char part[3];
      snprintf(part, sizeof(part), "%02X", mfrc522.uid.uidByte[i]);
      strcat(uid, part);
    }
    Serial.print("Card UID: ");
    Serial.println(uid);

    mfrc522.PICC_HaltA();
    mfrc522.PCD_StopCrypto1();

    int idx = buscarIndice(uid);

    uint32_t horaActual = (uint32_t)Time.now();
    bool habitacionCorrecta = idx >= 0
      && datos.p[idx].habitacion == (uint8_t)habitacionLector;
    bool vigente = habitacionCorrecta && Time.isValid()
      && datos.p[idx].checkin > 0
      && datos.p[idx].checkin <= horaActual
      && horaActual < datos.p[idx].checkout;

    if (vigente) {
      Serial.print("Acceso PERMITIDO: ");
      Serial.println(datos.p[idx].nombre);
      abrirPuerta(now, String("Permitido: ") + datos.p[idx].nombre);
      agregarHistorial(uid, datos.p[idx].nombre, true);
    } else {
      Serial.println(idx >= 0 ? "Acceso DENEGADO: estancia vencida o aún no iniciada" : "Acceso DENEGADO");
      estado = idx < 0 ? "Denegado"
        : (!habitacionCorrecta ? "Habitación incorrecta" : "Estancia no vigente");
      estadoVolverAt = now + 4000;
      reproducir(SONIDO_ERROR, sizeof(SONIDO_ERROR) / sizeof(SONIDO_ERROR[0]));
      if (idx < 0) uidlibre = uid;   // solo las tarjetas desconocidas se ofrecen para registro
      agregarHistorial(uid, idx >= 0 ? datos.p[idx].nombre : "", false);
    }
  }

  actualizarSonido();

  // Mientras el servo está abierto: si el sensor detecta algo, se mantiene abierto.
  // Se cierra cuando ya pasó el tiempo mínimo y el sensor lleva LIBRE_MS sin detectar nada.
  if (servoOpen) {
    if (hayObstaculo()) ultimaDeteccion = now;

    if (now > servoReturnAt && now - ultimaDeteccion >= LIBRE_MS) {
      myServo.write(ANGLE_CLOSED);
      servoOpen = false;
      if (estadoVolverAt == 0) estado = "Esperando";
    }
  }

  if (estadoVolverAt && now > estadoVolverAt) {
    if (servoOpen) estado = estadoAbierto;
    else estado = "Esperando";
    estadoVolverAt = 0;
  }
}