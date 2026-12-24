// Developer oracle only. Run against the official package verified by the lock.
import fs from "node:fs";
import {pathToFileURL} from "node:url";
import path from "node:path";
const [pkg,catalogPath,output]=process.argv.slice(2);
const {createCatalog}=await import(pathToFileURL(path.resolve(pkg,"dist/src/create.js")));
const data=JSON.parse(fs.readFileSync(catalogPath,"utf8"));const cat=createCatalog(data);
const singles=[...new Set(cat.curatedModels.flatMap(m=>m.languages))];
const cases=[[],["unknown-code"],["zh","en"],["zh-Hans","zh-Hant"],["iw","he"],["tl","fil"],["no","nb"],...singles.map(x=>[x]),...singles.map(x=>["en",x]),["zh","ja","en"],["en","ga","fr"]];
const r=cases.map(languages=>({languages,picks:cat.recommend(languages).map(x=>({id:x.model.id,roles:x.roles,status:x.status}))}));
fs.writeFileSync(output,JSON.stringify(r)+"\n");console.log(r.length+" independent cases generated");
