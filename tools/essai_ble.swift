// Essai Bluetooth depuis le Mac (joue le rôle d'Ator).
// Cherche la montre (service 710aa701-…), envoie dès la connexion les 4 vecteurs
// MESURES (format de l'application Ator), lit ETAT, puis se déconnecte.
// Compilation : swiftc -O tools/essai_ble.swift -o <dossier>/essai_ble
// Usage : essai_ble   (pas de code d'association)
import CoreBluetooth
import Foundation

let service = CBUUID(string: "710aa701-117b-42cd-b8ef-008c0ccdfafc")
let mesures = CBUUID(string: "710aa702-117b-42cd-b8ef-008c0ccdfafc")
let etat = CBUUID(string: "710aa703-117b-42cd-b8ef-008c0ccdfafc")

let vecteurs: [(String, [UInt8])] = [
    ("ralenti", [0x01, 0x0F, 0x5C, 0x03, 0x00, 0x00, 0x4D, 0x03, 0xAC, 0x0D, 0x01, 0x00]),
    ("route", [0x01, 0x0F, 0x2E, 0x09, 0x69, 0x03, 0x89, 0x03, 0xAC, 0x0D, 0x02, 0x00]),
    ("rouge", [0x01, 0x0B, 0x88, 0x0E, 0x54, 0x04, 0x00, 0x00, 0xAC, 0x0D, 0xFF, 0xFF]),
    ("arret", [0x01, 0x07, 0x00, 0x00, 0x00, 0x00, 0xC9, 0xFF, 0xA0, 0x0F, 0x07, 0x00]),
]

func journal(_ s: String) {
    let f = DateFormatter(); f.dateFormat = "HH:mm:ss"
    print("[\(f.string(from: Date()))] \(s)"); fflush(stdout)
}

final class Essai: NSObject, CBCentralManagerDelegate, CBPeripheralDelegate {
    var central: CBCentralManager!
    var montre: CBPeripheral?
    var cMesures: CBCharacteristic?
    var cEtat: CBCharacteristic?
    override init() { super.init(); central = CBCentralManager(delegate: self, queue: nil) }

    func centralManagerDidUpdateState(_ c: CBCentralManager) {
        switch c.state {
        case .poweredOn: journal("Bluetooth du Mac prêt, recherche de « Montre Ator »…")
            c.scanForPeripherals(withServices: [service])
        case .unauthorized: journal("REFUS : macOS n'autorise pas le Bluetooth pour ce programme"); exit(3)
        case .poweredOff: journal("Bluetooth du Mac éteint"); exit(4)
        default: journal("État Bluetooth : \(c.state.rawValue)")
        }
    }
    func centralManager(_ c: CBCentralManager, didDiscover p: CBPeripheral, advertisementData a: [String: Any], rssi: NSNumber) {
        journal("Trouvée : \(p.name ?? "?") (\(rssi) dBm)")
        c.stopScan(); montre = p; p.delegate = self; c.connect(p)
    }
    func centralManager(_ c: CBCentralManager, didConnect p: CBPeripheral) {
        journal("Connectée"); p.discoverServices([service])
    }
    func centralManager(_ c: CBCentralManager, didDisconnectPeripheral p: CBPeripheral, error: Error?) {
        journal("Déconnectée \(error.map { "(\($0.localizedDescription))" } ?? "")"); exit(0)
    }
    func peripheral(_ p: CBPeripheral, didDiscoverServices error: Error?) {
        guard let s = p.services?.first(where: { $0.uuid == service }) else { journal("Service absent"); exit(5) }
        p.discoverCharacteristics([mesures, etat], for: s)
    }
    func peripheral(_ p: CBPeripheral, didDiscoverCharacteristicsFor s: CBService, error: Error?) {
        for c in s.characteristics ?? [] {
            if c.uuid == mesures { cMesures = c }
            if c.uuid == etat { cEtat = c }
        }
        guard cMesures != nil else { journal("Caractéristique MESURES absente"); exit(5) }
        if let e = cEtat { p.setNotifyValue(true, for: e) }
        journal("Connectée sans code : envoi des vecteurs")
        envoyer(p)
    }
    func envoyer(_ p: CBPeripheral) {
        var i = 0
        Timer.scheduledTimer(withTimeInterval: 2.0, repeats: true) { t in
            guard let m = self.cMesures, i < vecteurs.count * 2 else {
                t.invalidate()
                if let e = self.cEtat { p.readValue(for: e) }
                DispatchQueue.main.asyncAfter(deadline: .now() + 1.5) { self.central.cancelPeripheralConnection(p) }
                return
            }
            let (nom, octets) = vecteurs[i % vecteurs.count]
            journal("MESURES \(nom)")
            p.writeValue(Data(octets), for: m, type: .withoutResponse)
            i += 1
        }
    }
    func peripheral(_ p: CBPeripheral, didUpdateValueFor c: CBCharacteristic, error: Error?) {
        if c.uuid == etat, let v = c.value {
            journal("ETAT : \(v.map { String(format: "%02X", $0) }.joined(separator: " "))")
        }
    }
}

let essai = Essai()
DispatchQueue.main.asyncAfter(deadline: .now() + 60) { journal("Fin (60 s)"); exit(6) }
RunLoop.main.run()
