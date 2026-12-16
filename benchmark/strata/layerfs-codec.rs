//! Isolate LayerFS independent payload encoding and decoding, without any store or cache.
use layerfs_content::file::{cdc::FastCdc, encode_whole_file_payload, mapping::encode_chunk_object};
use layerfs_content::ObjectRole;
use layerfs_storage::encoding::{
    delta::record, encode_full, CodecProfile, CompressionWorkspace, DecompressionWorkspace,
    EncodedRecord,
};
use layerfs_storage::pack::PackLane;
use layerfs_storage::save::SaveProfile;
use layerfs_storage::{StorageCapacities, StoragePolicy};
use std::borrow::Cow;
use std::path::PathBuf;

const CUTOFF: usize = 128 * 1024;
const PAGE: usize = 4096;

/// Parse the unassembled record using the upstream framing and verify the complete payload.
fn inspect<'a>(
    item: &'a EncodedRecord,
    profile: CodecProfile,
    decoder: &mut DecompressionWorkspace,
    expected: &[u8],
) -> (Cow<'a, [u8]>, usize) {
    // Whole-file length fields are still present until pack assembly, as in a singleton.
    let lane = match item.lane {
        PackLane::WholeFile => PackLane::Singleton,
        lane => lane,
    };
    let raw = record::parse(lane, &item.record, item.canonical_length).unwrap();
    assert!(raw.base.is_none());
    assert_eq!(raw.raw_length, expected.len());
    let bytes = if item.is_stored() {
        Cow::Borrowed(raw.frame)
    } else {
        Cow::Owned(decoder.decompress(profile, raw.frame, raw.raw_length).unwrap())
    };
    assert_eq!(bytes.as_ref(), expected);
    (bytes, raw.frame.len())
}

/// Count bytes, not throughput. Group requests by file to bound memory by the largest file.
fn main() {
    let root = PathBuf::from(std::env::args().nth(1).unwrap());
    let trace = std::fs::read_to_string(std::env::args().nth(2).unwrap()).unwrap();
    let mut tokens = trace.split_ascii_whitespace();
    let files = tokens.next().unwrap().parse::<usize>().unwrap();
    let requests = tokens.next().unwrap().parse::<usize>().unwrap();
    let names: Vec<_> = tokens.by_ref().take(files).collect();
    assert_eq!(names.len(), files);
    let mut offsets = vec![Vec::new(); files];
    for _ in 0..requests {
        let mut number = || tokens.next().unwrap().parse::<usize>().unwrap();
        let (id, offset, _, _) = (number(), number(), number(), number());
        offsets[id].push(offset);
    }
    assert!(tokens.next().is_none());
    let policy = StoragePolicy::new(1, CUTOFF as u64, 8, 4);
    let capacities = StorageCapacities::from_policy(policy).unwrap();
    let mut encoder = CompressionWorkspace::new().unwrap();
    let mut decoder = DecompressionWorkspace::new().unwrap();
    let mut save = SaveProfile::default();
    let (mut objects, mut stored, mut stored_bytes, mut total, mut frames) = (0, 0, 0, 0, 0);
    let (mut seeks, mut decodes, mut decoded, mut hits) = (0, 0, 0, 0);
    for (i, name) in names.into_iter().enumerate() {
        assert!(name.starts_with('m') && !name.contains('/'));
        let file = std::fs::read(root.join(name)).unwrap();
        let whole = file.len() < CUTOFF;
        let (role, profile) = if whole {
            (ObjectRole::WholeFile, CodecProfile::whole_file(&capacities))
        } else {
            (ObjectRole::Chunk, CodecProfile::chunk())
        };
        let mut records = Vec::new();
        let mut end = 0;
        let mut encode = |input: &[u8]| {
            let canonical = if whole {
                encode_whole_file_payload(input)
            } else {
                encode_chunk_object(input)
            }
            .unwrap();
            let item = encode_full(&canonical, role, &capacities, &mut encoder, &mut save).unwrap();
            let (_, width) = inspect(&item, profile, &mut decoder, &file[end..end + input.len()]);
            objects += 1;
            total += input.len();
            frames += width;
            if item.is_stored() {
                stored += 1;
                stored_bytes += width;
            }
            end += input.len();
            records.push((end, item));
        };
        if whole {
            if !file.is_empty() {
                encode(&file);
            }
        } else {
            FastCdc::new()
                .scan(file.as_slice(), |chunk| {
                    encode(chunk);
                    Ok(())
                })
                .unwrap();
        }
        assert_eq!(end, file.len());
        for &offset in &offsets[i] {
            let first = records.partition_point(|(end, _)| *end <= offset);
            let mut pos = offset;
            let mut compressed = false;
            for (end, item) in &records[first..] {
                let begin = end - item.raw_length;
                let (raw, _) = inspect(item, profile, &mut decoder, &file[begin..*end]);
                if !item.is_stored() {
                    compressed = true;
                    decodes += 1;
                    decoded += raw.len();
                }
                let next = (*end).min(offset + PAGE);
                assert_eq!(&raw[pos - begin..next - begin], &file[pos..next]);
                pos = next;
                if pos == offset + PAGE {
                    break;
                }
            }
            assert_eq!(pos, offset + PAGE);
            hits += usize::from(compressed);
            seeks += 1;
        }
    }
    assert_eq!(seeks, requests);
    println!(
        "{files},{total},{objects},{stored},{stored_bytes},{frames},{seeks},{hits},{decodes},{decoded}"
    );
}
