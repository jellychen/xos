// Emits the C++ fixture initializer for the selected catalog on standard output.
import * as crypto from 'node:crypto';

const kind = process.argv[2];
const message = Buffer.from('abc');
const aad = Buffer.from('associated data');
const ciphertext = new Map();

if (kind === 'digest') {
    console.log(`// Node.js ${process.versions.node} digests of the UTF-8 string "abc".`);
    for (const name of crypto.getHashes()) {
        const digest = crypto.createHash(name).update(message).digest('hex');
        const words = digest.match(/.{1,64}/g);
        console.log(`    {"${name}",`);
        for (const word of words) console.log(`     "${word}"`);
        console.log('    },');
    }
} else if (kind === 'cipher') {
    console.log(`// Node.js ${process.versions.node} provider encryption vectors.`);
    for (const name of crypto.getCiphers()) {
        const info = crypto.getCipherInfo(name);
        const authenticated = ['gcm', 'ocb', 'ccm'].includes(info.mode) ||
            name === 'chacha20-poly1305';
        const key = Buffer.from(Array.from({ length: info.keyLength }, (_, index) => index));
        const iv = info.ivLength ? Buffer.alloc(info.ivLength) : null;
        const plaintext = Buffer.alloc(info.mode === 'wrap' && name.endsWith('-pad') ? 29 : 32, 0x61);
        const cipher = crypto.createCipheriv(
            name, key, iv, authenticated ? { authTagLength: 16 } : {});
        if (authenticated) cipher.setAAD(aad, { plaintextLength: plaintext.length });
        // Aliases for CMS 3DES can share a captured valid ciphertext despite internal randomness.
        const encoded = Buffer.concat([cipher.update(plaintext), cipher.final()]).toString('hex');
        if (info.nid === 246 && !ciphertext.has(info.nid)) ciphertext.set(info.nid, encoded);
        const tag = authenticated ? cipher.getAuthTag().toString('hex') : '';
        console.log(`    {"${name}",`);
        for (const word of (ciphertext.get(info.nid) ?? encoded).match(/.{1,64}/g)) {
            console.log(`     "${word}"`);
        }
        console.log(`     ,"${tag}"},`);
    }
} else {
    throw new Error('Usage: node generate-node-vectors.mjs digest|cipher');
}
