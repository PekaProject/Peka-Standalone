import CryptoKit
import Foundation

@_cdecl("peka_sha256")
public func hash(_ message: UnsafeRawPointer, _ count: Int, _ result: UnsafeMutableRawPointer) {
    let digest = SHA256.hash(data: UnsafeRawBufferPointer(start: message, count: count))
    digest.withUnsafeBytes { bytes in
        result.copyMemory(from: bytes.baseAddress!, byteCount: bytes.count)
    }
}

@_cdecl("peka_ed25519_verify")
public func verify(_ key: UnsafeRawPointer, _ message: UnsafeRawPointer, _ count: Int,
                   _ signature: UnsafeRawPointer) -> Int32 {
    guard let signer = try? Curve25519.Signing.PublicKey(rawRepresentation: Data(bytes: key, count: 32)) else {
        return 0
    }
    let bytes = UnsafeRawBufferPointer(start: message, count: count)
    return signer.isValidSignature(Data(bytes: signature, count: 64), for: bytes) ? 1 : 0
}
