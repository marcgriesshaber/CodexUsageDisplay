import { access, readFile } from "node:fs/promises";
import path from "node:path";
import { fileURLToPath } from "node:url";

const projectRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const documentPairs = [
  ["README.md", "README.zh-CN.md"],
  ["CONTRIBUTING.md", "CONTRIBUTING.zh-CN.md"],
  ["CODE_OF_CONDUCT.md", "CODE_OF_CONDUCT.zh-CN.md"],
  ["SECURITY.md", "SECURITY.zh-CN.md"],
  ["docs/transport.md", "docs/transport.zh-CN.md"],
  ["docs/troubleshooting.md", "docs/troubleshooting.zh-CN.md"],
  ["ui-simulator/README.md", "ui-simulator/README.zh-CN.md"],
];
const bilingualDocuments = documentPairs.flat();
const requiredDocuments = [
  ...bilingualDocuments,
  "docs/README.md",
  "docs/GETTING-STARTED.md",
  "docs/SCREENSHOTS.md",
  "docs/BEGLEITDIENST.md",
];
const errors = [];
const anchorCache = new Map();

function report(file, message) {
  errors.push(`${file}: ${message}`);
}

function headings(markdown, level) {
  const prefix = "#".repeat(level);
  return markdown
    .split(/\r?\n/u)
    .filter((line) => line.startsWith(`${prefix} `) && !line.startsWith(`${prefix}#`))
    .map((line) => line.slice(level + 1).trim());
}

function outsideCodeFences(markdown) {
  let inFence = false;
  return markdown
    .split(/\r?\n/u)
    .map((line) => {
      if (/^\s*```/u.test(line)) {
        inFence = !inFence;
        return "";
      }
      return inFence ? "" : line;
    })
    .join("\n");
}

function hasEmoji(value) {
  return /\p{Extended_Pictographic}/u.test(value);
}

function localTargets(markdown) {
  const targets = [];
  const markdownLink = /!?\[[^\]]*\]\(([^)]+)\)/gu;
  const htmlAttribute = /\b(?:href|src)=["']([^"']+)["']/giu;
  for (const match of markdown.matchAll(markdownLink)) targets.push(match[1].trim());
  for (const match of markdown.matchAll(htmlAttribute)) targets.push(match[1].trim());
  return targets;
}

function cleanTarget(target) {
  const withoutTitle = target.replace(/^<|>$/gu, "").split(/\s+["']/u, 1)[0];
  return withoutTitle.split("#", 1)[0];
}

function targetFragment(target) {
  const withoutTitle = target.replace(/^<|>$/gu, "").split(/\s+["']/u, 1)[0];
  const hashIndex = withoutTitle.indexOf("#");
  return hashIndex >= 0 ? withoutTitle.slice(hashIndex + 1) : "";
}

function githubLikeSlug(heading) {
  return heading
    .replace(/<[^>]+>/gu, "")
    .replace(/\p{Extended_Pictographic}|\uFE0F/gu, "")
    .toLocaleLowerCase("en-US")
    .replace(/[^\p{Letter}\p{Number}\s_-]/gu, "")
    .trim()
    .replace(/\s+/gu, "-");
}

async function exists(target) {
  try {
    await access(target);
    return true;
  } catch {
    return false;
  }
}

async function anchorsInMarkdown(absolute) {
  if (anchorCache.has(absolute)) return anchorCache.get(absolute);
  const markdown = outsideCodeFences(await readFile(absolute, "utf8"));
  const anchors = new Set(
    [...markdown.matchAll(/<a\s+(?:id|name)=["']([^"']+)["'][^>]*>/giu)].map(
      (match) => match[1],
    ),
  );
  for (let level = 1; level <= 6; level += 1) {
    for (const heading of headings(markdown, level)) anchors.add(githubLikeSlug(heading));
  }
  anchorCache.set(absolute, anchors);
  return anchors;
}

for (const file of requiredDocuments) {
  const bilingual = bilingualDocuments.includes(file);
  const absolute = path.join(projectRoot, file);
  if (!(await exists(absolute))) {
    report(file, "required document is missing");
    continue;
  }

  const markdown = await readFile(absolute, "utf8");
  const prose = outsideCodeFences(markdown);
  const firstLines = markdown.split(/\r?\n/u).slice(0, 12).join("\n");
  if (bilingual && (!firstLines.includes("English") || !firstLines.includes("简体中文"))) {
    report(file, "language switch must appear within the first 12 lines");
  }

  const checkedHeadings = [1, 2, 3].flatMap((level) =>
    headings(prose, level).map((heading) => ({ heading, level })),
  );
  for (const { heading, level } of checkedHeadings) {
    if (bilingual && !hasEmoji(heading)) report(file, `H${level} heading has no icon: ${heading}`);
  }

  const duplicateHeadings = checkedHeadings
    .map(({ heading }) => heading)
    .map((heading) => heading.replace(/\p{Extended_Pictographic}|\uFE0F/gu, "").trim())
    .filter((heading, index, values) => values.indexOf(heading) !== index);
  if (duplicateHeadings.length > 0) {
    report(file, `duplicate heading would create an ambiguous anchor: ${duplicateHeadings[0]}`);
  }

  const fenceCount = markdown.split(/\r?\n/u).filter((line) => line.startsWith("```")).length;
  if (fenceCount % 2 !== 0) report(file, "unbalanced fenced code block");

  for (const match of prose.matchAll(/!\[([^\]]*)\]\([^)]+\)/gu)) {
    if (!match[1].trim()) report(file, "Markdown image is missing alt text");
  }
  for (const match of prose.matchAll(/<img\b[^>]*>/giu)) {
    if (!/\balt=["'][^"']+["']/iu.test(match[0])) {
      report(file, "HTML image is missing alt text");
    }
  }

  if (/(?:[A-Za-z]:\\Users\\|file:\/\/)/iu.test(markdown)) {
    report(file, "contains a machine-specific local path or file URI");
  }

  const definedAnchors = new Set(
    [...prose.matchAll(/<a\s+(?:id|name)=["']([^"']+)["'][^>]*>/giu)].map(
      (match) => match[1],
    ),
  );
  for (const { heading } of checkedHeadings) definedAnchors.add(githubLikeSlug(heading));
  for (const match of prose.matchAll(/\]\(#([^)]+)\)/gu)) {
    if (!definedAnchors.has(match[1])) report(file, `local anchor does not exist: #${match[1]}`);
  }

  for (const rawTarget of localTargets(prose)) {
    if (/^(?:https?:|mailto:|#)/iu.test(rawTarget)) continue;
    const target = cleanTarget(rawTarget);
    const encodedFragment = targetFragment(rawTarget);
    if (!target) continue;
    let decoded;
    let fragment;
    try {
      decoded = decodeURIComponent(target);
      fragment = decodeURIComponent(encodedFragment);
    } catch {
      report(file, `link contains invalid percent encoding: ${target}`);
      continue;
    }
    const resolved = path.resolve(path.dirname(absolute), decoded);
    const relativeToRoot = path.relative(projectRoot, resolved);
    if (relativeToRoot.startsWith("..") || path.isAbsolute(relativeToRoot)) {
      report(file, `local link escapes the repository: ${target}`);
      continue;
    }
    if (!(await exists(resolved))) {
      report(file, `local link target does not exist: ${target}`);
      continue;
    }
    if (fragment && path.extname(resolved).toLocaleLowerCase("en-US") === ".md") {
      const targetAnchors = await anchorsInMarkdown(resolved);
      if (!targetAnchors.has(fragment)) {
        report(file, `local link anchor does not exist: ${target}#${encodedFragment}`);
      }
    }
  }

  const cjkCount = (markdown.match(/[\u3400-\u9fff]/gu) ?? []).length;
  if (bilingual && !file.includes(".zh-CN.") && cjkCount > 20) {
    report(file, `default English document contains ${cjkCount} CJK characters`);
  }
  if (file.includes(".zh-CN.") && cjkCount < 100) {
    report(file, "Simplified Chinese document appears incomplete");
  }
}

for (const [englishFile, chineseFile] of documentPairs) {
  const englishPath = path.join(projectRoot, englishFile);
  const chinesePath = path.join(projectRoot, chineseFile);
  if (!(await exists(englishPath)) || !(await exists(chinesePath))) continue;
  const english = await readFile(englishPath, "utf8");
  const chinese = await readFile(chinesePath, "utf8");
  const englishHeader = english.split(/\r?\n/u).slice(0, 12).join("\n");
  const chineseHeader = chinese.split(/\r?\n/u).slice(0, 12).join("\n");
  if (
    !englishHeader.includes(path.basename(chineseFile)) ||
    !/(?:\*\*|<strong>)English(?:\*\*|<\/strong>)/u.test(englishHeader)
  ) {
    report(englishFile, "language switch must select English and link to the Chinese file");
  }
  if (
    !chineseHeader.includes(path.basename(englishFile)) ||
    !/(?:\*\*|<strong>)简体中文(?:\*\*|<\/strong>)/u.test(chineseHeader)
  ) {
    report(chineseFile, "language switch must select Chinese and link to the English file");
  }
  for (const level of [2, 3]) {
    const englishCount = headings(english, level).length;
    const chineseCount = headings(chinese, level).length;
    if (englishCount !== chineseCount) {
      report(`${englishFile} ↔ ${chineseFile}`, `H${level} count differs (${englishCount} vs ${chineseCount})`);
    }
  }
}

const englishPaths = new Set(documentPairs.map(([file]) => path.join(projectRoot, file)));
const chinesePaths = new Set(documentPairs.map(([, file]) => path.join(projectRoot, file)));
for (const [englishFile, chineseFile] of documentPairs) {
  for (const [file, oppositePaths, language] of [
    [englishFile, chinesePaths, "Chinese"],
    [chineseFile, englishPaths, "English"],
  ]) {
    const absolute = path.join(projectRoot, file);
    const markdown = (await readFile(absolute, "utf8")).split(/\r?\n/u).slice(12).join("\n");
    for (const rawTarget of localTargets(outsideCodeFences(markdown))) {
      if (/^(?:https?:|mailto:|#)/iu.test(rawTarget)) continue;
      const target = cleanTarget(rawTarget);
      if (!target) continue;
      const resolved = path.resolve(path.dirname(absolute), decodeURIComponent(target));
      if (oppositePaths.has(resolved)) {
        report(file, `body links to the ${language} document instead of its localized counterpart: ${target}`);
      }
    }
  }
}

if (errors.length > 0) {
  console.error(`Documentation checks failed (${errors.length}):`);
  for (const error of errors) console.error(`- ${error}`);
  process.exitCode = 1;
} else {
  console.log(`Documentation checks passed for ${requiredDocuments.length} files.`);
}
