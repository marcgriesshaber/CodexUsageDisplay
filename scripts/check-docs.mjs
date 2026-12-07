import { access, readdir, readFile } from "node:fs/promises";
import path from "node:path";
import { fileURLToPath } from "node:url";

const projectRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const documents = [
  "README.md",
  "CONTRIBUTING.md",
  "CODE_OF_CONDUCT.md",
  "SECURITY.md",
  "AGENTS.md",
  "THIRD_PARTY_NOTICES.md",
  ".github/pull_request_template.md",
  "ui-simulator/README.md",
  ...(await readdir(path.join(projectRoot, "docs"), { recursive: true }))
    .filter((file) => file.endsWith(".md"))
    .sort()
    .map((file) => path.join("docs", file)),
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

for (const file of documents) {
  const absolute = path.join(projectRoot, file);
  if (!(await exists(absolute))) {
    report(file, "required document is missing");
    continue;
  }

  const markdown = await readFile(absolute, "utf8");
  const prose = outsideCodeFences(markdown);
  if (/\.[a-z]{2}-[A-Z]{2}\.md$/u.test(file) || /\p{Script=Han}/u.test(prose)) {
    report(file, "use the canonical English documentation");
  }

  const checkedHeadings = [1, 2, 3, 4, 5, 6].flatMap((level) => headings(prose, level));
  const duplicateHeadings = checkedHeadings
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
  for (const heading of checkedHeadings) definedAnchors.add(githubLikeSlug(heading));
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
}

if (errors.length > 0) {
  console.error(`Documentation checks failed (${errors.length}):`);
  for (const error of errors) console.error(`- ${error}`);
  process.exitCode = 1;
} else {
  console.log(`Documentation checks passed for ${documents.length} files.`);
}
