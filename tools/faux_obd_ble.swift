// Faux module OBD « ELM327 » en Bluetooth basse consommation, sur le Mac,
// pour essayer AtorSpeed sans voiture. Il se fait passer seulement pour lui-même :
// nom « OBDII-ESSAI » (modifiable), service des clones FFF0 (FFF1 notification,
// FFF2 écriture). Il répond comme un ELM327 (écho, espaces, invite « > », « ? » aux
// commandes refusées) et donne un régime qui varie (voiture simulée : Clio II phase 2).
//
// Compilation : swiftc -O tools/faux_obd_ble.swift -o <dossier>/faux_obd_ble
// Usage : faux_obd_ble [--allure k|can|mesures|mesures-can] [--refus ATAT2,010C1] [--muet] [--contact-coupe]
//                      [--pointe 5600] [--fixe 3000] [--nom OBDII-ESSAI] [--duree 600]
//   --allure k     ligne K (ISO 9141-2) : ~250 ms par réponse (défaut)
//   --allure can   CAN 500 kbit/s : ~50 ms par réponse
//   --allure mesures      plusieurs mesures, Clio II inventée (diesel) en ligne K,
//                         réponse en 250 ms, ne donne PAS son VIN (09 02 -> NO DATA)
//   --allure mesures-can  plusieurs mesures en CAN 500 kbit/s (50 ms), donne un VIN de
//                         test « TESTATR… » (jamais un vrai) ; valeurs plausibles et inventées
//   kill -USR1 <pid>  coupe / remet le contact (le moteur ne répond plus / répond de nouveau)
//   --refus        commandes répondues « ? » (comme un module qui ne les connaît pas)
//   --muet         accepte la connexion mais ne répond jamais (module occupé)
//   --contact-coupe  le moteur ne répond pas (« UNABLE TO CONNECT »)
//   --pointe N     une pointe à N tr/min dans chaque cycle (pour passer le maximum)
//   --fixe N       régime constant
//   --duree S      arrêt tout seul après S secondes (600 par défaut)
// Allures k et can : toute commande OBD autre que « 01 0C » est notée « INATTENDUE » (AtorSpeed n'en envoie pas).
// Allures mesures : seuls le mode 01 et « 09 02 » sont attendus ; tout autre mode (défauts 03, 04, 07,
// 0A…) est noté « INATTENDUE » (seules des lectures sont attendues).
import CoreBluetooth
import Foundation

func journal(_ s: String) {
    let f = DateFormatter(); f.dateFormat = "HH:mm:ss.SSS"
    print("[\(f.string(from: Date()))] \(s)"); fflush(stdout)
}

var allureK = true
var mesures = false      // plusieurs mesures
var refus = Set<String>()
var muet = false
var contactCoupe = false
var pointe = 0
var fixe = -1
var nom = "OBDII-ESSAI"
var duree = 600.0
var a = CommandLine.arguments.dropFirst().makeIterator()
while let x = a.next() {
    switch x {
    case "--allure":
        let v = (a.next() ?? "k").lowercased()
        allureK = v == "k" || v == "mesures"
        mesures = v.hasPrefix("mesures")
    case "--refus": refus = Set((a.next() ?? "").uppercased().split(separator: ",").map(String.init))
    case "--muet": muet = true
    case "--contact-coupe": contactCoupe = true
    case "--pointe": pointe = Int(a.next() ?? "0") ?? 0
    case "--fixe": fixe = Int(a.next() ?? "-1") ?? -1
    case "--nom": nom = a.next() ?? nom
    case "--duree": duree = Double(a.next() ?? "600") ?? 600
    default: journal("Option inconnue : \(x)"); exit(2)
    }
}

let uService = CBUUID(string: "FFF0")
let uNotif = CBUUID(string: "FFF1")
let uEcrire = CBUUID(string: "FFF2")
let debut = Date()

// Régime d'une Clio II simulée : ralenti, montée, passage de rapport, montée, décélération (cycle de 12 s).
func regime(_ t: Double) -> Int {
    if fixe >= 0 { return fixe }
    let c = t.truncatingRemainder(dividingBy: 12.0)
    var r: Double
    switch c {
    case ..<3: r = 800 + 20 * sin(c * 7)
    case ..<7: r = 800 + (Double(max(pointe, 4300)) - 800) * (c - 3) / 4
    case ..<7.3: r = Double(max(pointe, 4300)) - (Double(max(pointe, 4300)) - 2000) * (c - 7) / 0.3
    case ..<10: r = 2000 + 1800 * (c - 7.3) / 2.7
    default: r = 3800 - 3000 * (c - 10) / 2
    }
    return Int(r)
}

// --- Voiture simulée à plusieurs mesures (Clio II phase 2 inventée, diesel) ---
// Cycle de 90 s : ralenti, démarrage, route à ~90 km/h, ralentissement, arrêt. Valeurs inventées.
let vinEssai = "TESTATR3060000001"   // VIN de test (jamais un vrai), seulement en mesures-can

func vitesseKmh(_ t: Double) -> Double {
    let c = t.truncatingRemainder(dividingBy: 90.0)
    switch c {
    case ..<8: return 0
    case ..<30: return 90 * (1 - cos((c - 8) / 22 * Double.pi)) / 2
    case ..<60: return 90 + 5 * sin((c - 30) / 5)
    case ..<75: return 90 - 40 * (c - 60) / 15
    case ..<82: return 50
    default: return max(0, 50 - 50 * (c - 82) / 8)
    }
}

func regimeMesures(_ t: Double) -> Int {
    if fixe >= 0 { return fixe }
    let v = vitesseKmh(t)
    if v < 3 { return Int(800 + 15 * sin(t * 3)) }
    let rapports: [Double] = [120, 65, 42, 31, 25]   // tr/min par km/h
    var r = v * rapports[0]
    for k in rapports where v * k >= 1300 { r = v * k }
    return Int(max(r, 900))
}

func acceleration(_ t: Double) -> Double { (vitesseKmh(t + 0.5) - vitesseKmh(t - 0.5)) }   // km/h par seconde

// PID annoncés (01 00, 01 20, 01 40, 01 60) et valeurs (octets de données).
let pidsK: Set<Int> = [0x04, 0x05, 0x0B, 0x0C, 0x0D, 0x0F, 0x11, 0x1C, 0x20, 0x23, 0x33]
let pidsCan: Set<Int> = [0x01, 0x04, 0x05, 0x0B, 0x0C, 0x0D, 0x0F, 0x10, 0x11, 0x1C, 0x1F, 0x20, 0x21, 0x23, 0x2F,
                         0x33, 0x40, 0x42, 0x46, 0x49, 0x5C, 0x5E, 0x60, 0x62]

func masque(_ base: Int, _ pids: Set<Int>) -> UInt32 {
    var m: UInt32 = 0
    for p in pids where p > base && p <= base + 0x20 { m |= 1 << UInt32(31 - (p - base - 1)) }
    return m
}

func octets(_ pid: Int, _ t: Double) -> [Int]? {
    let pids = allureK ? pidsK : pidsCan
    if [0x00, 0x20, 0x40, 0x60].contains(pid) {
        let m = masque(pid, pids)
        if pid != 0 && !pids.contains(pid) { return nil }
        return [Int(m >> 24), Int((m >> 16) & 0xFF), Int((m >> 8) & 0xFF), Int(m & 0xFF)]
    }
    guard pids.contains(pid) else { return nil }
    let v = vitesseKmh(t), acc = acceleration(t), rpm = Double(regimeMesures(t))
    let charge = max(12, min(95, 18 + acc * 9 + v * 0.25))
    func u16(_ x: Double) -> [Int] { let n = max(0, min(65535, Int(x))); return [n >> 8, n & 0xFF] }
    switch pid {
    case 0x04: return [Int(charge * 255 / 100)]
    case 0x05: return [Int(20 + 68 * (1 - exp(-t / 240))) + 40]                 // liquide : 20 -> 88 °C
    case 0x0B: return [Int(100 + charge * 0.9)]                                   // turbo : 100 à 185 kPa
    case 0x0C: return u16(rpm * 4)
    case 0x0D: return [Int(v.rounded())]
    case 0x0F: return [18 + 40 + Int(3 * sin(t / 50))]                            // air : ~18 °C
    case 0x10: return u16((4 + rpm / 1000 * charge / 8) * 100)                    // g/s
    case 0x11: return [Int(min(100, 10 + charge * 0.8) * 255 / 100)]
    case 0x1C: return [0x06]
    case 0x1F: return u16(t)
    case 0x21: return u16(0)
    case 0x23: return u16((25000 + rpm * 20 + charge * 900) / 10)                 // rampe : 300 à 1600 bar
    case 0x2F: return [Int(62 * 255 / 100)]
    case 0x33: return [99]
    case 0x42: return u16(14150 + 40 * sin(t / 7))                                // 14,15 V
    case 0x46: return [9 + 40]                                                    // 9 °C dehors (Aube, novembre)
    case 0x49: return [Int(min(100, max(0, acc * 12 + 15)) * 255 / 100)]
    case 0x5C: return [Int(20 + 70 * (1 - exp(-t / 400))) + 40]
    case 0x5E: return u16(max(0.6, charge * rpm / 9000) * 20)                     // L/h
    case 0x62: return [Int(charge) + 125]
    default: return [0]
    }
}

final class FauxModule: NSObject, CBPeripheralManagerDelegate {
    var pm: CBPeripheralManager!
    var cNotif: CBMutableCharacteristic!
    var entree = ""
    var echo = true
    var espaces = true
    var adaptatif = false
    var cherche = true      // protocole à chercher (après ATZ / ATSP0)
    var occupe = false
    var aEnvoyer: [Data] = []
    var nbRegime = 0
    var nbRegimeFenetre = 0
    var debutFenetre = Date()
    var commandes: [String: Int] = [:]
    var inattendues = 0
    var pendantUneAutre = 0
    var abonnes = 0
    var nbToutes = 0
    var nbToutesFenetre = 0
    var parPid: [String: Int] = [:]

    override init() {
        super.init()
        pm = CBPeripheralManager(delegate: self, queue: nil)
    }

    func peripheralManagerDidUpdateState(_ p: CBPeripheralManager) {
        switch p.state {
        case .poweredOn:
            cNotif = CBMutableCharacteristic(type: uNotif, properties: [.notify], value: nil, permissions: [.readable])
            let cEcrire = CBMutableCharacteristic(type: uEcrire, properties: [.write, .writeWithoutResponse],
                                                  value: nil, permissions: [.writeable])
            let s = CBMutableService(type: uService, primary: true)
            s.characteristics = [cNotif, cEcrire]
            p.add(s)
        case .unauthorized: journal("REFUS : macOS n'autorise pas le Bluetooth pour ce programme"); exit(3)
        case .poweredOff: journal("Bluetooth du Mac éteint"); exit(4)
        default: journal("État Bluetooth : \(p.state.rawValue)")
        }
    }

    func peripheralManager(_ p: CBPeripheralManager, didAdd service: CBService, error: Error?) {
        if let e = error { journal("Service refusé : \(e)"); exit(5) }
        p.startAdvertising([CBAdvertisementDataLocalNameKey: nom, CBAdvertisementDataServiceUUIDsKey: [uService]])
        journal("Faux module « \(nom) » annoncé (FFF0), allure \(allureK ? "ligne K" : "CAN")"
                + (mesures ? (allureK ? ", plusieurs mesures, sans VIN" : ", plusieurs mesures, VIN de test") : "")
                + (muet ? ", MUET" : "") + (contactCoupe ? ", contact coupé" : "")
                + (refus.isEmpty ? "" : ", refuse \(refus.sorted().joined(separator: ","))"))
    }

    func peripheralManager(_ p: CBPeripheralManager, central: CBCentral, didSubscribeTo c: CBCharacteristic) {
        abonnes += 1
        journal("Montre abonnée aux réponses (MTU \(central.maximumUpdateValueLength + 3))")
    }

    func peripheralManager(_ p: CBPeripheralManager, central: CBCentral, didUnsubscribeFrom c: CBCharacteristic) {
        abonnes -= 1
        journal("Montre désabonnée (déconnectée)")
        echo = true; espaces = true; adaptatif = false; cherche = true; occupe = false; entree = ""
    }

    func peripheralManager(_ p: CBPeripheralManager, didReceiveWrite requests: [CBATTRequest]) {
        for r in requests {
            if let v = r.value, let s = String(data: v, encoding: .ascii) { entree += s }
        }
        if let premier = requests.first, premier.characteristic.properties.contains(.write) {
            p.respond(to: premier, withResult: .success)
        }
        while let i = entree.firstIndex(of: "\r") {
            let cmd = String(entree[..<i]).trimmingCharacters(in: .whitespaces)
            entree = String(entree[entree.index(after: i)...])
            traiter(cmd)
        }
    }

    func envoyer(_ texte: String) {
        var d = Data(texte.utf8)
        while !d.isEmpty {           // morceaux de 20 octets, comme les clones
            let n = min(20, d.count)
            aEnvoyer.append(d.prefix(n))
            d.removeFirst(n)
        }
        vider()
    }

    func vider() {
        while let d = aEnvoyer.first {
            if !pm.updateValue(d, for: cNotif, onSubscribedCentrals: nil) { return }
            aEnvoyer.removeFirst()
        }
    }

    func peripheralManagerIsReady(toUpdateSubscribers p: CBPeripheralManager) { vider() }

    func repondre(_ cmd: String, _ corps: String, apres ms: Int) {
        occupe = true
        DispatchQueue.main.asyncAfter(deadline: .now() + .milliseconds(ms)) {
            self.occupe = false
            self.envoyer((self.echo ? cmd + "\r" : "") + corps + "\r\r>")
        }
    }

    func traiter(_ brut: String) {
        let cmd = brut.uppercased().replacingOccurrences(of: " ", with: "")
        if muet { commandes["(muet)", default: 0] += 1; return }
        if cmd.isEmpty { return }
        if occupe { pendantUneAutre += 1; journal("ATTENTION : « \(cmd) » reçue pendant une autre requête") }
        if mesures {
            commandes[cmd.hasPrefix("AT") ? cmd : (cmd.hasPrefix("01") || cmd == "0902" ? "OBD " + cmd : "AUTRE " + cmd), default: 0] += 1
        } else {
            commandes[cmd.hasPrefix("010C") ? cmd : (cmd.hasPrefix("AT") ? cmd : "AUTRE " + cmd), default: 0] += 1
        }
        if refus.contains(cmd) { journal("\(cmd) -> ?"); repondre(brut, "?", apres: 20); return }
        if mesures && !cmd.hasPrefix("AT") { traiterMesures(brut, cmd); return }
        switch cmd {
        case "ATZ":
            echo = true; espaces = true; adaptatif = false; cherche = true
            journal("ATZ (réinitialisation)")
            repondre(brut, "\rELM327 v2.1", apres: 800)
        case "ATI": repondre(brut, "ELM327 v2.1", apres: 20)
        case "ATE0": repondre(brut, "OK", apres: 20); echo = false
        case "ATE1": echo = true; repondre(brut, "OK", apres: 20)
        case "ATS0": espaces = false; repondre(brut, "OK", apres: 20)
        case "ATS1": espaces = true; repondre(brut, "OK", apres: 20)
        case "ATL0", "ATL1", "ATH0", "ATH1", "ATAT0": repondre(brut, "OK", apres: 20)
        case "ATAT1", "ATAT2": adaptatif = true; repondre(brut, "OK", apres: 20)
        case "ATSP0": cherche = true; repondre(brut, "OK", apres: 20)
        case "ATDPN": repondre(brut, allureK ? "A3" : "A6", apres: 20)
        case "010C", "010C1":
            let t = Date().timeIntervalSince(debut)
            if contactCoupe {
                repondre(brut, "SEARCHING...\rUNABLE TO CONNECT", apres: allureK ? 4000 : 1200)
                return
            }
            var ms = allureK ? 250 : 50
            if cmd == "010C" { ms += allureK ? (adaptatif ? 100 : 200) : (adaptatif ? 30 : 60) }
            var avant = ""
            if cherche { avant = "SEARCHING...\r"; ms += allureK ? 3000 : 500; cherche = false }
            let r = regime(t) * 4
            let o = String(format: espaces ? "41 0C %02X %02X " : "410C%02X%02X", r >> 8, r & 0xFF)
            nbRegime += 1
            nbRegimeFenetre += 1
            repondre(brut, avant + o, apres: ms)
        default:
            if cmd.hasPrefix("AT") {
                repondre(brut, "?", apres: 20)
            } else {
                inattendues += 1
                journal("INATTENDUE : « \(cmd) » (AtorSpeed ne doit demander que 01 0C)")
                repondre(brut, "NO DATA", apres: 50)
            }
        }
    }

    // Mode 01 (mesures annoncées seulement) et 09 02, rien d'autre.
    func traiterMesures(_ brut: String, _ cmd: String) {
        let t = Date().timeIntervalSince(debut)
        let base = allureK ? 250 : 50
        if cmd == "0902" {
            if allureK || contactCoupe { repondre(brut, "NO DATA", apres: base); return }
            let o = Array("\u{49}\u{02}\u{01}".utf8) + Array(vinEssai.utf8)   // 49 02 01 + 17 caractères
            let h = o.map { String(format: "%02X", $0) }
            let sep = espaces ? " " : ""
            func trame(_ i: Int, _ a: Int, _ b: Int) -> String { "\(i):" + sep + h[a..<min(b, h.count)].joined(separator: sep) }
            let corps = "014" + sep + "\r" + trame(0, 0, 6) + "\r" + trame(1, 6, 13) + "\r" + trame(2, 13, 20)
            journal("0902 -> VIN de test (3 trames CAN)")
            repondre(brut, corps, apres: base + 30)
            return
        }
        guard cmd.hasPrefix("01"), cmd.count == 4 || (cmd.count == 5 && cmd.hasSuffix("1")),
              let pid = Int(cmd.dropFirst(2).prefix(2), radix: 16) else {
            inattendues += 1
            journal("INATTENDUE : « \(cmd) » (seuls le mode 01 et 09 02 sont attendus)")
            repondre(brut, "NO DATA", apres: 50)
            return
        }
        var ms = base + (cmd.count == 4 && pid != 0 && pid % 0x20 != 0 ? (allureK ? 100 : 30) : 0)
        var avant = ""
        if contactCoupe { repondre(brut, "SEARCHING...\rUNABLE TO CONNECT", apres: allureK ? 4000 : 1200); return }
        if cherche { avant = "SEARCHING...\r"; ms += allureK ? 3000 : 500; cherche = false }
        parPid[String(format: "%02X", pid), default: 0] += 1
        guard let d = octets(pid, t) else { repondre(brut, avant + "NO DATA", apres: ms); return }
        let sep = espaces ? " " : ""
        let o = (["41", String(format: "%02X", pid)] + d.map { String(format: "%02X", $0 & 0xFF) }).joined(separator: sep)
        if pid == 0x0C { nbRegime += 1; nbRegimeFenetre += 1 }
        nbToutes += 1
        nbToutesFenetre += 1
        repondre(brut, avant + o + sep, apres: ms)
    }

    func bilan() {
        let s = Date().timeIntervalSince(debutFenetre)
        if mesures && nbToutesFenetre > 0 {
            journal(String(format: "%d réponses en %.1f s : %.2f par seconde (régime %.2f par seconde)", nbToutesFenetre, s,
                           Double(nbToutesFenetre) / s, Double(nbRegimeFenetre) / s))
        } else if nbRegimeFenetre > 0 {
            journal(String(format: "%d réponses de régime en %.1f s : %.1f par seconde", nbRegimeFenetre, s,
                           Double(nbRegimeFenetre) / s))
        }
        nbRegimeFenetre = 0
        nbToutesFenetre = 0
        debutFenetre = Date()
    }

    func fin() {
        bilan()
        pm.stopAdvertising()
        pm.removeAllServices()
        journal("Arrêt. Commandes reçues : " + commandes.sorted { $0.key < $1.key }.map { "\($0.key)×\($0.value)" }
                .joined(separator: ", "))
        journal("Régime demandé \(nbRegime) fois ; commandes inattendues : \(inattendues) ; "
                + "requêtes pendant une autre : \(pendantUneAutre)")
        if mesures {
            journal("Réponses par PID : " + parPid.sorted { $0.key < $1.key }.map { "\($0.key)×\($0.value)" }
                    .joined(separator: ", ") + " ; toutes : \(nbToutes)")
        }
        exit(0)
    }
}

let module = FauxModule()
Timer.scheduledTimer(withTimeInterval: 5, repeats: true) { _ in module.bilan() }
DispatchQueue.main.asyncAfter(deadline: .now() + duree) { module.fin() }
signal(SIGINT, SIG_IGN)
let sigint = DispatchSource.makeSignalSource(signal: SIGINT, queue: .main)
sigint.setEventHandler { module.fin() }
sigint.resume()
signal(SIGUSR1, SIG_IGN)
let sigusr1 = DispatchSource.makeSignalSource(signal: SIGUSR1, queue: .main)
sigusr1.setEventHandler {
    contactCoupe.toggle()
    journal(contactCoupe ? "Contact COUPÉ (le moteur ne répond plus)" : "Contact REMIS (le moteur répond)")
}
sigusr1.resume()
signal(SIGTERM, SIG_IGN)
let sigterm = DispatchSource.makeSignalSource(signal: SIGTERM, queue: .main)
sigterm.setEventHandler { module.fin() }
sigterm.resume()
RunLoop.main.run()
